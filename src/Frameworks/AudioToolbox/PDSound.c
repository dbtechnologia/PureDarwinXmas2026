// PDSound.c - reads uncompressed sound files into memory and plays them through an AudioQueue, see PDSound.h
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// formats: Multimedia Programming Interface and Data Specifications 1.0 (WAVE), Audio Interchange File Format 1.3
// and AIFF-C, Apple Core Audio Format Specification 1.0, and the Sun .au header

#include "PDSound.h"
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_FILE (256u << 20)
#define MAX_SOUND_CHANNELS 8
#define QUEUE_BUFFERS 3

struct pdSound {
    pthread_mutex_t lock;
    // interleaved native floats
    float *samples;
    size_t frames;
    UInt32 channels;
    Float64 rate;
    // the next frame to queue, past the end while the silent tail plays
    size_t position;
    size_t tail;
    // NULL unless playing or paused
    AudioQueueRef queue;
    UInt32 queued;
    Boolean paused, loops;
    Float32 volume;
    PDSoundFinishedProc finished;
    void *finishedData;
    // finished queues are disposed of and finished procs run here, in order
    dispatch_queue_t work;
};

enum sampleKind { kSigned, kUnsigned, kFloat };

struct layout {
    const uint8_t *data;
    size_t size;
    UInt32 channels, bits;
    Float64 rate;
    enum sampleKind kind;
    Boolean big;
};

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }
static uint64_t be64(const uint8_t *p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }
static uint32_t be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t le16(const uint8_t *p) { return (uint32_t)p[1] << 8 | p[0]; }

static Float64 beDouble(const uint8_t *p)
{
    uint64_t bits = be64(p);
    Float64 v;

    memcpy(&v, &bits, sizeof(v));
    return v;
}

// AIFF keeps its rate as an 80 bit extended number: sign and exponent, then the mantissa with its leading one
static Float64 beExtended(const uint8_t *p)
{
    int exponent = (int)(be16(p) & 0x7fff) - 16383 - 63;

    return ldexp((Float64)be64(p + 2), exponent);
}

static Boolean parseWave(const uint8_t *p, size_t length, struct layout *l)
{
    Boolean format = false;

    for (size_t at = 12; at + 8 <= length;) {
        size_t size = le32(p + at + 4), left = length - at - 8;
        const uint8_t *body = p + at + 8;

        // a file cut short, or written by a program that never filled the size in, plays as far as it goes
        if (size > left)
            size = left;
        if (memcmp(p + at, "fmt ", 4) == 0 && size >= 16) {
            UInt32 tag = le16(body);

            // WAVE_FORMAT_EXTENSIBLE has the real tag at the head of its sub-format GUID
            if (tag == 0xfffe && size >= 26)
                tag = le16(body + 24);
            if (tag != 1 && tag != 3)
                return false;
            l->channels = le16(body + 2);
            l->rate = le32(body + 4);
            l->bits = le16(body + 14);
            l->kind = tag == 3 ? kFloat : l->bits == 8 ? kUnsigned : kSigned;
            format = true;
        } else if (memcmp(p + at, "data", 4) == 0) {
            l->data = body;
            l->size = size;
            return format;
        }
        at += 8 + size + (size & 1);
    }
    return false;
}

static Boolean parseAIFF(const uint8_t *p, size_t length, struct layout *l)
{
    Boolean compressed = memcmp(p + 8, "AIFC", 4) == 0, format = false;

    l->big = true;
    for (size_t at = 12; at + 8 <= length;) {
        size_t size = be32(p + at + 4), left = length - at - 8;
        const uint8_t *body = p + at + 8;

        if (size > left)
            size = left;
        if (memcmp(p + at, "COMM", 4) == 0 && size >= 18) {
            l->channels = be16(body);
            l->bits = be16(body + 6);
            l->rate = beExtended(body + 8);
            l->kind = kSigned;
            if (compressed && size >= 22) {
                const uint8_t *type = body + 18;

                if (memcmp(type, "sowt", 4) == 0) {
                    l->big = false;
                } else if (memcmp(type, "fl32", 4) == 0 || memcmp(type, "FL32", 4) == 0) {
                    l->kind = kFloat;
                    l->bits = 32;
                } else if (memcmp(type, "fl64", 4) == 0 || memcmp(type, "FL64", 4) == 0) {
                    l->kind = kFloat;
                    l->bits = 64;
                } else if (memcmp(type, "raw ", 4) == 0) {
                    l->kind = kUnsigned;
                } else if (memcmp(type, "NONE", 4) != 0 && memcmp(type, "twos", 4) != 0 && memcmp(type, "in24", 4) != 0 &&
                           memcmp(type, "in32", 4) != 0) {
                    return false;
                }
            }
            format = true;
        } else if (memcmp(p + at, "SSND", 4) == 0 && size >= 8) {
            size_t offset = be32(body);

            if (offset > size - 8)
                return false;
            l->data = body + 8 + offset;
            l->size = size - 8 - offset;
        }
        // the chunks come in any order
        if (format && l->data)
            return true;
        at += 8 + size + (size & 1);
    }
    return false;
}

static Boolean parseCAF(const uint8_t *p, size_t length, struct layout *l)
{
    Boolean format = false;

    for (size_t at = 8; at + 12 <= length;) {
        uint64_t size = be64(p + at + 4);
        size_t left = length - at - 12;
        const uint8_t *body = p + at + 12;

        // a data chunk may give -1 for a size, it then runs to the end of the file
        if (size > left)
            size = left;
        if (memcmp(p + at, "desc", 4) == 0 && size >= 32) {
            UInt32 flags = be32(body + 12);

            if (memcmp(body + 8, "lpcm", 4) != 0)
                return false;
            l->rate = beDouble(body);
            l->channels = be32(body + 24);
            l->bits = be32(body + 28);
            l->kind = flags & 1 ? kFloat : kSigned;
            l->big = (flags & 2) == 0;
            format = true;
        } else if (memcmp(p + at, "data", 4) == 0 && size >= 4) {
            // an edit count comes before the samples
            l->data = body + 4;
            l->size = (size_t)size - 4;
            return format;
        }
        at += 12 + (size_t)size;
    }
    return false;
}

static Boolean parseSun(const uint8_t *p, size_t length, struct layout *l)
{
    size_t offset = be32(p + 4), size = be32(p + 8);

    if (length < 24 || offset < 24 || offset > length)
        return false;
    switch (be32(p + 12)) {
    case 2: l->bits = 8; break;
    case 3: l->bits = 16; break;
    case 4: l->bits = 24; break;
    case 5: l->bits = 32; break;
    case 6: l->bits = 32; l->kind = kFloat; break;
    case 7: l->bits = 64; l->kind = kFloat; break;
    default: return false;
    }
    l->big = true;
    l->rate = be32(p + 16);
    l->channels = be32(p + 20);
    l->data = p + offset;
    // an unknown size is all ones
    l->size = size > length - offset ? length - offset : size;
    return true;
}

static float readFloat(const uint8_t *p, UInt32 bytes, const struct layout *l)
{
    uint64_t v = 0;

    for (UInt32 i = 0; i < bytes; i++)
        v = v << 8 | p[l->big ? i : bytes - 1 - i];
    if (l->kind == kFloat) {
        if (bytes == 8) {
            Float64 d;
            memcpy(&d, &v, sizeof(d));
            return (float)d;
        }
        uint32_t single = (uint32_t)v;
        float f;
        memcpy(&f, &single, sizeof(f));
        return f;
    }
    // to the top of 32 bits, so that every width shares one scale
    uint32_t top = (uint32_t)(v << (32 - 8 * bytes));
    if (l->kind == kUnsigned)
        top ^= 0x80000000u;
    return (float)(int32_t)top / 2147483648.0f;
}

static PDSoundRef newSound(float *samples, size_t frames, UInt32 channels, Float64 rate)
{
    PDSoundRef s = calloc(1, sizeof(*s));

    if (s == NULL) {
        free(samples);
        return NULL;
    }
    pthread_mutex_init(&s->lock, NULL);
    s->samples = samples;
    s->frames = frames;
    s->channels = channels;
    s->rate = rate;
    s->volume = 1;
    // a buffer comes back once the device has taken it, not once it was heard: a fifth of a second of silence
    // after the sound keeps its end from being cut off
    s->tail = (size_t)(rate / 5);
    s->work = dispatch_queue_create("org.puredarwin.audiotoolbox.sound", NULL);
    return s;
}

PDSoundRef PDSoundCreate(const void *bytes, size_t length)
{
    const uint8_t *p = bytes;
    struct layout l = { 0 };
    Boolean ok = false;

    if (p == NULL || length < 16)
        return NULL;
    if (memcmp(p, "RIFF", 4) == 0 && memcmp(p + 8, "WAVE", 4) == 0)
        ok = parseWave(p, length, &l);
    else if (memcmp(p, "FORM", 4) == 0 && (memcmp(p + 8, "AIFF", 4) == 0 || memcmp(p + 8, "AIFC", 4) == 0))
        ok = parseAIFF(p, length, &l);
    else if (memcmp(p, "caff", 4) == 0)
        ok = parseCAF(p, length, &l);
    else if (memcmp(p, ".snd", 4) == 0)
        ok = parseSun(p, length, &l);
    if (!ok || l.channels < 1 || l.channels > MAX_SOUND_CHANNELS || !(l.rate >= 1000 && l.rate <= 768000))
        return NULL;
    // AIFF rounds odd widths up to whole bytes, the sample at the top
    UInt32 width = (l.bits + 7) / 8;
    if (l.kind == kFloat ? width != 4 && width != 8 : width < 1 || width > 4)
        return NULL;

    size_t frames = l.size / (width * l.channels);
    if (frames == 0)
        return NULL;
    float *samples = malloc(frames * l.channels * sizeof(float));
    if (samples == NULL)
        return NULL;
    for (size_t i = 0; i < frames * l.channels; i++)
        samples[i] = readFloat(l.data + i * width, width, &l);
    return newSound(samples, frames, l.channels, l.rate);
}

PDSoundRef PDSoundCreateWithFile(const char *path)
{
    PDSoundRef s = NULL;
    struct stat st;
    int fd = path ? open(path, O_RDONLY | O_CLOEXEC) : -1;

    if (fd < 0)
        return NULL;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= MAX_FILE) {
        size_t size = (size_t)st.st_size, have = 0;
        uint8_t *bytes = malloc(size);

        while (bytes && have < size) {
            ssize_t n = read(fd, bytes + have, size - have);
            if (n <= 0)
                break;
            have += (size_t)n;
        }
        if (bytes)
            s = PDSoundCreate(bytes, have);
        free(bytes);
    }
    close(fd);
    return s;
}

PDSoundRef PDSoundCreateAlert(void)
{
    const Float64 rate = 48000;
    size_t frames = (size_t)(rate * 0.25);
    float *samples = malloc(frames * sizeof(float));

    if (samples == NULL)
        return NULL;
    // a struck bar: a tone with a weaker one above it, 4 ms to rise and then dying away to nothing at the end
    for (size_t i = 0; i < frames; i++) {
        Float64 t = i / rate, left = 1 - (Float64)i / frames;
        Float64 level = (t < 0.004 ? t / 0.004 : 1) * exp(-14 * t) * left;

        samples[i] = (float)(0.35 * level * (sin(2 * M_PI * 660 * t) + 0.3 * sin(2 * M_PI * 1980 * t)));
    }
    return newSound(samples, frames, 1, rate);
}

// the next stretch of the sound, then its silent tail, 0 frames at the end. with the lock held
static UInt32 fill(PDSoundRef s, AudioQueueBufferRef b)
{
    UInt32 bpf = s->channels * sizeof(float), room = b->mAudioDataBytesCapacity / bpf;

    if (s->loops && s->position >= s->frames)
        s->position = 0;
    if (s->position < s->frames) {
        size_t n = s->frames - s->position;
        if (n > room)
            n = room;
        memcpy(b->mAudioData, s->samples + s->position * s->channels, n * bpf);
        s->position += n;
        room = (UInt32)n;
    } else {
        size_t n = s->frames + s->tail - s->position;
        if (n > room)
            n = room;
        memset(b->mAudioData, 0, n * bpf);
        s->position += n;
        room = (UInt32)n;
    }
    b->mAudioDataByteSize = room * bpf;
    return room;
}

// a buffer that has played, on the queue's callback thread
static void refill(void *data, AudioQueueRef q, AudioQueueBufferRef b)
{
    PDSoundRef s = data;

    pthread_mutex_lock(&s->lock);
    // a queue being disposed of hands its buffers back too
    if (s->queue == q) {
        if (fill(s, b) == 0 || AudioQueueEnqueueBuffer(q, b, 0, NULL) != noErr)
            s->queued--;
        if (s->queued == 0) {
            PDSoundFinishedProc proc = s->finished;
            void *procData = s->finishedData;

            s->queue = NULL;
            s->position = 0;
            // disposing of a queue on its own thread would pull it from under that thread
            dispatch_async(s->work, ^{
                AudioQueueDispose(q, true);
                if (proc)
                    proc(s, procData);
            });
        }
    }
    pthread_mutex_unlock(&s->lock);
}

Boolean PDSoundPlay(PDSoundRef s)
{
    AudioQueueRef q = NULL;

    if (s == NULL)
        return false;
    AudioStreamBasicDescription format = {
        .mSampleRate = s->rate,
        .mFormatID = kAudioFormatLinearPCM,
        .mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked,
        .mBytesPerPacket = s->channels * sizeof(float),
        .mFramesPerPacket = 1,
        .mBytesPerFrame = s->channels * sizeof(float),
        .mChannelsPerFrame = s->channels,
        .mBitsPerChannel = 32,
    };

    pthread_mutex_lock(&s->lock);
    if (s->queue || AudioQueueNewOutput(&format, refill, s, NULL, NULL, 0, &q) != noErr) {
        pthread_mutex_unlock(&s->lock);
        return false;
    }
    if (s->position >= s->frames)
        s->position = 0;
    s->queue = q;
    s->queued = 0;
    s->paused = false;
    AudioQueueSetParameter(q, kAudioQueueParam_Volume, s->volume);
    // a quarter of a second each
    UInt32 size = (UInt32)(s->rate / 4) * format.mBytesPerFrame;
    for (int i = 0; i < QUEUE_BUFFERS; i++) {
        AudioQueueBufferRef b;

        if (AudioQueueAllocateBuffer(q, size, &b) != noErr || fill(s, b) == 0)
            break;
        if (AudioQueueEnqueueBuffer(q, b, 0, NULL) != noErr)
            break;
        s->queued++;
    }
    Boolean ok = s->queued > 0 && AudioQueueStart(q, NULL) == noErr;
    if (!ok)
        s->queue = NULL;
    pthread_mutex_unlock(&s->lock);
    if (!ok)
        AudioQueueDispose(q, true);
    return ok;
}

Boolean PDSoundPause(PDSoundRef s)
{
    Boolean ok = false;

    if (s == NULL)
        return false;
    pthread_mutex_lock(&s->lock);
    if (s->queue && !s->paused)
        ok = s->paused = AudioQueuePause(s->queue) == noErr;
    pthread_mutex_unlock(&s->lock);
    return ok;
}

Boolean PDSoundResume(PDSoundRef s)
{
    Boolean ok = false;

    if (s == NULL)
        return false;
    pthread_mutex_lock(&s->lock);
    if (s->queue && s->paused) {
        ok = AudioQueueStart(s->queue, NULL) == noErr;
        s->paused = !ok;
    }
    pthread_mutex_unlock(&s->lock);
    return ok;
}

Boolean PDSoundStop(PDSoundRef s)
{
    if (s == NULL)
        return false;
    pthread_mutex_lock(&s->lock);
    AudioQueueRef q = s->queue;
    s->queue = NULL;
    s->paused = false;
    s->position = 0;
    pthread_mutex_unlock(&s->lock);
    // it waits for the callback thread, which may be waiting for the lock
    if (q)
        AudioQueueDispose(q, true);
    return q != NULL;
}

void PDSoundDispose(PDSoundRef s)
{
    if (s == NULL)
        return;
    PDSoundStop(s);
    // what refill left there uses the sound
    dispatch_sync(s->work, ^{ });
    dispatch_release(s->work);
    pthread_mutex_destroy(&s->lock);
    free(s->samples);
    free(s);
}

void PDSoundSetFinishedProc(PDSoundRef s, PDSoundFinishedProc proc, void *data)
{
    if (s == NULL)
        return;
    pthread_mutex_lock(&s->lock);
    s->finished = proc;
    s->finishedData = data;
    pthread_mutex_unlock(&s->lock);
}

Boolean PDSoundIsPlaying(PDSoundRef s)
{
    if (s == NULL)
        return false;
    pthread_mutex_lock(&s->lock);
    Boolean playing = s->queue != NULL && !s->paused;
    pthread_mutex_unlock(&s->lock);
    return playing;
}

void PDSoundSetVolume(PDSoundRef s, Float32 volume)
{
    if (s == NULL)
        return;
    pthread_mutex_lock(&s->lock);
    s->volume = volume < 0 ? 0 : volume > 1 ? 1 : volume;
    if (s->queue)
        AudioQueueSetParameter(s->queue, kAudioQueueParam_Volume, s->volume);
    pthread_mutex_unlock(&s->lock);
}

void PDSoundSetLoops(PDSoundRef s, Boolean loops)
{
    if (s == NULL)
        return;
    pthread_mutex_lock(&s->lock);
    s->loops = loops;
    pthread_mutex_unlock(&s->lock);
}

Float64 PDSoundDuration(PDSoundRef s)
{
    return s ? s->frames / s->rate : 0;
}

// counts what was queued, up to three quarters of a second ahead of what is heard
Float64 PDSoundCurrentTime(PDSoundRef s)
{
    if (s == NULL)
        return 0;
    pthread_mutex_lock(&s->lock);
    size_t at = s->position < s->frames ? s->position : s->frames;
    pthread_mutex_unlock(&s->lock);
    return at / s->rate;
}

void PDSoundSetCurrentTime(PDSoundRef s, Float64 seconds)
{
    if (s == NULL || !(seconds >= 0))
        return;
    pthread_mutex_lock(&s->lock);
    s->position = seconds >= s->frames / s->rate ? s->frames : (size_t)(seconds * s->rate);
    pthread_mutex_unlock(&s->lock);
}

const struct pdSoundPlayer kPDSoundPlayer = {
    PDSoundCreate, PDSoundCreateWithFile, PDSoundDispose, PDSoundSetFinishedProc, PDSoundPlay, PDSoundPause, PDSoundResume,
    PDSoundStop, PDSoundIsPlaying, PDSoundSetVolume, PDSoundSetLoops, PDSoundDuration, PDSoundCurrentTime, PDSoundSetCurrentTime,
};
