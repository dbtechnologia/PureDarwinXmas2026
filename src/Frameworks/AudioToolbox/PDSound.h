// PDSound.h - a sound held in memory and played on the output device: system sounds here, NSSound in AppKit
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDSOUND_H
#define PDSOUND_H

#include <AudioToolbox/AudioToolbox.h>

// not among the framework's exports, AppKit gets them as kPDAudioFormatProperty_SoundPlayer
#pragma GCC visibility push(hidden)

typedef struct pdSound *PDSoundRef;
// runs on a queue of its own when a sound has played to its end, not after PDSoundStop
typedef void (*PDSoundFinishedProc)(PDSoundRef sound, void *data);

// uncompressed WAVE, AIFF, AIFF-C, CAF and Sun audio, NULL for anything else
PDSoundRef PDSoundCreate(const void *bytes, size_t length);
PDSoundRef PDSoundCreateWithFile(const char *path);
// the alert, made here as the system ships no sound files
PDSoundRef PDSoundCreateAlert(void);
// waits for a finished proc that is running, so not from that proc
void PDSoundDispose(PDSoundRef sound);
void PDSoundSetFinishedProc(PDSoundRef sound, PDSoundFinishedProc proc, void *data);

// false when it is playing already or there is no output device
Boolean PDSoundPlay(PDSoundRef sound);
Boolean PDSoundPause(PDSoundRef sound);
Boolean PDSoundResume(PDSoundRef sound);
Boolean PDSoundStop(PDSoundRef sound);
Boolean PDSoundIsPlaying(PDSoundRef sound);
void PDSoundSetVolume(PDSoundRef sound, Float32 volume);
void PDSoundSetLoops(PDSoundRef sound, Boolean loops);
Float64 PDSoundDuration(PDSoundRef sound);
Float64 PDSoundCurrentTime(PDSoundRef sound);
void PDSoundSetCurrentTime(PDSoundRef sound, Float64 seconds);

// what AudioFormatGetProperty answers for it, NSSound.m has the same struct: only ever add to the end
enum { kPDAudioFormatProperty_SoundPlayer = 'pdsp' };
struct pdSoundPlayer {
    PDSoundRef (*create)(const void *bytes, size_t length);
    PDSoundRef (*createWithFile)(const char *path);
    void (*dispose)(PDSoundRef sound);
    void (*setFinishedProc)(PDSoundRef sound, PDSoundFinishedProc proc, void *data);
    Boolean (*play)(PDSoundRef sound);
    Boolean (*pause)(PDSoundRef sound);
    Boolean (*resume)(PDSoundRef sound);
    Boolean (*stop)(PDSoundRef sound);
    Boolean (*isPlaying)(PDSoundRef sound);
    void (*setVolume)(PDSoundRef sound, Float32 volume);
    void (*setLoops)(PDSoundRef sound, Boolean loops);
    Float64 (*duration)(PDSoundRef sound);
    Float64 (*currentTime)(PDSoundRef sound);
    void (*setCurrentTime)(PDSoundRef sound, Float64 seconds);
};
extern const struct pdSoundPlayer kPDSoundPlayer;

#pragma GCC visibility pop

#endif
