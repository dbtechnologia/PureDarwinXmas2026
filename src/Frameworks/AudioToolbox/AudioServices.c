// AudioServices.c - system sounds: short uncompressed files kept in memory, and the alert
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "PDSound.h"
#include <dispatch/dispatch.h>
#include <limits.h>
#include <pthread.h>
#include <stdlib.h>

enum { kSystemSoundID_UserPreferredAlert = 0x1000 };

enum {
    kAudioServicesSystemSoundUnspecifiedError = -1500,
    kAudioServicesBadSystemSoundIDError = -1501,
};

struct systemSound {
    SystemSoundID id;
    PDSoundRef sound;
    CFRunLoopRef runLoop;
    CFStringRef mode;
    AudioServicesSystemSoundCompletionProc completion;
    void *clientData;
    struct systemSound *next;
};

static pthread_mutex_t sLock = PTHREAD_MUTEX_INITIALIZER;
static struct systemSound *sSounds;
// the first ID handed out, past the ones Apple reserves (0x1000 is the user's alert, 0xFFF vibrates)
static SystemSoundID sNextID = 0x2000;

// playing and disposing happen here, a client's main thread never waits for coreaudiod
static dispatch_queue_t soundQueue(void)
{
    static dispatch_queue_t queue;
    static dispatch_once_t once;

    dispatch_once(&once, ^{ queue = dispatch_queue_create("org.puredarwin.audiotoolbox.services", NULL); });
    return queue;
}

// with the lock held
static struct systemSound *find(SystemSoundID id)
{
    struct systemSound *s = sSounds;

    while (s && s->id != id)
        s = s->next;
    return s;
}

// a sound played to its end: its completion runs on the client's run loop
static void soundFinished(PDSoundRef sound, void *data)
{
    SystemSoundID id = (SystemSoundID)(uintptr_t)data;

    (void)sound;
    pthread_mutex_lock(&sLock);
    struct systemSound *s = find(id);
    if (s && s->completion) {
        AudioServicesSystemSoundCompletionProc completion = s->completion;
        void *clientData = s->clientData;

        CFRunLoopPerformBlock(s->runLoop, s->mode, ^{ completion(id, clientData); });
        CFRunLoopWakeUp(s->runLoop);
    }
    pthread_mutex_unlock(&sLock);
}

// with the lock held
static struct systemSound *add(SystemSoundID id, PDSoundRef sound)
{
    struct systemSound *s = calloc(1, sizeof(*s));

    if (s == NULL)
        return NULL;
    s->id = id;
    s->sound = sound;
    s->next = sSounds;
    sSounds = s;
    PDSoundSetFinishedProc(sound, soundFinished, (void *)(uintptr_t)id);
    return s;
}

// with the lock held
static void removeCompletion(struct systemSound *s)
{
    if (s->runLoop)
        CFRelease(s->runLoop);
    if (s->mode)
        CFRelease(s->mode);
    s->runLoop = NULL;
    s->mode = NULL;
    s->completion = NULL;
    s->clientData = NULL;
}

OSStatus AudioServicesCreateSystemSoundID(CFURLRef inFileURL, SystemSoundID *outSystemSoundID)
{
    char path[PATH_MAX];

    if (outSystemSoundID)
        *outSystemSoundID = 0;
    if (inFileURL == NULL || outSystemSoundID == NULL)
        return kAudio_ParamError;
    if (!CFURLGetFileSystemRepresentation(inFileURL, true, (UInt8 *)path, sizeof(path)))
        return kAudio_ParamError;
    PDSoundRef sound = PDSoundCreateWithFile(path);
    if (sound == NULL)
        return kAudioServicesSystemSoundUnspecifiedError;
    pthread_mutex_lock(&sLock);
    struct systemSound *s = add(sNextID, sound);
    if (s)
        *outSystemSoundID = sNextID++;
    pthread_mutex_unlock(&sLock);
    if (s == NULL) {
        PDSoundDispose(sound);
        return kAudio_MemFullError;
    }
    return noErr;
}

OSStatus AudioServicesDisposeSystemSoundID(SystemSoundID inSystemSoundID)
{
    struct systemSound *s = NULL;

    pthread_mutex_lock(&sLock);
    // the alert belongs to the system
    if (inSystemSoundID != kSystemSoundID_UserPreferredAlert) {
        for (struct systemSound **p = &sSounds; *p; p = &(*p)->next) {
            if ((*p)->id == inSystemSoundID) {
                s = *p;
                *p = s->next;
                removeCompletion(s);
                break;
            }
        }
    }
    pthread_mutex_unlock(&sLock);
    if (s == NULL)
        return kAudioServicesBadSystemSoundIDError;
    // behind a play that is still waiting its turn
    dispatch_async(soundQueue(), ^{
        PDSoundDispose(s->sound);
        free(s);
    });
    return noErr;
}

void AudioServicesPlaySystemSound(SystemSoundID inSystemSoundID)
{
    pthread_mutex_lock(&sLock);
    struct systemSound *s = find(inSystemSoundID);
    if (s == NULL && inSystemSoundID == kSystemSoundID_UserPreferredAlert) {
        PDSoundRef alert = PDSoundCreateAlert();

        s = alert ? add(inSystemSoundID, alert) : NULL;
        if (alert && s == NULL)
            PDSoundDispose(alert);
    }
    if (s) {
        PDSoundRef sound = s->sound;
        Boolean alert = inSystemSoundID == kSystemSoundID_UserPreferredAlert;

        // queued under the lock, so that a dispose always comes after it
        dispatch_async(soundQueue(), ^{
            // a sound starts over, a burst of alerts is one alert
            if (!alert)
                PDSoundStop(sound);
            PDSoundPlay(sound);
        });
    }
    pthread_mutex_unlock(&sLock);
}

void AudioServicesPlayAlertSound(SystemSoundID inSystemSoundID)
{
    AudioServicesPlaySystemSound(inSystemSoundID);
}

OSStatus AudioServicesAddSystemSoundCompletion(SystemSoundID sound, CFRunLoopRef runLoop, CFStringRef mode,
                                               AudioServicesSystemSoundCompletionProc completion, void *clientData)
{
    OSStatus err = noErr;

    if (completion == NULL)
        return kAudio_ParamError;
    pthread_mutex_lock(&sLock);
    struct systemSound *s = find(sound);
    if (s) {
        removeCompletion(s);
        s->runLoop = (CFRunLoopRef)CFRetain(runLoop ? runLoop : CFRunLoopGetMain());
        s->mode = (CFStringRef)CFRetain(mode ? mode : kCFRunLoopDefaultMode);
        s->completion = completion;
        s->clientData = clientData;
    } else {
        err = kAudioServicesBadSystemSoundIDError;
    }
    pthread_mutex_unlock(&sLock);
    return err;
}

void AudioServicesRemoveSystemSoundCompletion(SystemSoundID sound)
{
    pthread_mutex_lock(&sLock);
    struct systemSound *s = find(sound);
    if (s)
        removeCompletion(s);
    pthread_mutex_unlock(&sLock);
}
