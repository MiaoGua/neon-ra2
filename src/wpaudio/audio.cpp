// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).
#include "always.h"
#ifdef RA2_MODERN_BUILD
#include "audbag.h"
#include "auddsnd.h"
#include "audplay.h"
#include "audevent.h"
#include "ion.h"
#include "vox.h"
#include "wwmous.h"
#endif
#include "geometry.h"
#include "mixfile.h"
#include "ccfile.h"
#include "auddev.h"
#include "audformat.h"
#include "audtimer.h"
#include "audlevel.h"
#include "theme.h"
#ifdef RA2_MODERN_BUILD
#include <intrin.h>
#endif

// SYNTHETIC: GAMEMD 0x00406920 SYMBOL
// _$E2
// SYNTHETIC: GAMEMD 0x00406950 SYMBOL
// _$E5
// SYNTHETIC: GAMEMD 0x00406970 SYMBOL
// _$E8
// SYNTHETIC: GAMEMD 0x00406990 SYMBOL
// _$E11
// SYNTHETIC: GAMEMD 0x004069B0 SYMBOL
// _$E14
// SYNTHETIC: GAMEMD 0x004069D0 SYMBOL
// _$E17
// SYNTHETIC: GAMEMD 0x004069F0 SYMBOL
// _$E20
// SYNTHETIC: GAMEMD 0x00406A30 SYMBOL
// _$E23
// SYNTHETIC: GAMEMD 0x00406A60 SYMBOL
// _$E26
// SYNTHETIC: GAMEMD 0x00406A90 SYMBOL
// _$E29
// SYNTHETIC: GAMEMD 0x00406AC0 SYMBOL
// _$E32
// SYNTHETIC: GAMEMD 0x00406AD0 SYMBOL
// _$E35
// SYNTHETIC: GAMEMD 0x00406AF0 SYMBOL
// _$E38

class PKey;
extern PKey FastKey;
#ifndef RA2_MODERN_BUILD
extern void * Audio_SystemDSDHandle;

struct AudioIDXData;
struct ChronoScreenEffect { static bool Active(void); };
#endif
void Call_Back(void);

#ifndef RA2_MODERN_BUILD
void __fastcall AudioIDXData_Destroy(AudioIDXData * idx);
AudioIDXData * __fastcall AudioIDXData_Create(char const * name, int flags);
void AudioSetUp_Call(void);
void __fastcall AudioLoadSystem_Call(void * driver);
#endif
AudioDevice * __fastcall AudioOpenDevice(int index, AudioFormat * format);
int __fastcall AudioDeviceCreateChannels(AudioDevice * device, int mode);
void __fastcall AudioDeviceStopAllChannels(AudioDevice * device, int mode);
void __fastcall AudioDevicePauseAllChannels(AudioDevice * device, int mode);
void __fastcall AudioDeviceResumeAllChannels(AudioDevice * device, int mode);
void __fastcall AudioDeviceDestroy(AudioDevice * device);
#ifndef RA2_MODERN_BUILD
int __fastcall AudioEventSetUp_Call(AudioDevice * device, AudioIDXData * idx);
#endif
void AudioEventCloseDown(void);
void AudioServiceAllEvents(void);
void AudioKillAllEvents(void);
void AudioPauseAllEvents(void);
void AudioResumeAllEvents(void);
void AudioStreamerStopAllStreams(void);
#ifndef RA2_MODERN_BUILD
void AudioStreamerInit_Call(void);
#endif
void AudioStreamerDeinit(void);
void Sound_Service(void);
void Sound_Pause_All(void);
void Sound_Resume_All(void);
#ifndef RA2_MODERN_BUILD
void Speech_Init(void);
#endif
void Speech_Shutdown(void);
void Speak_AI(void);
#ifndef RA2_MODERN_BUILD
void Aux_Stream_Init(void);
#endif
void Aux_Stream_Shutdown(void);
void Aux_Stream_Pause(void);
void Taunt_Resume(void);
#ifndef RA2_MODERN_BUILD
void Theme_Suspend(void);
#endif
void Theme_Resume(void);
#ifndef RA2_MODERN_BUILD
void Process_Mouse_Unthreaded(void);
#endif
void AudioLoseFocus(void);
void AudioRegainFocus(void);

AudioIDXData * AudioIDX;
AudioDevice * AudioMainDevice;
int AudioEnabled;
int AudioFocusLocks;
MixFileClass * AudioMix;
MixFileClass * ScoresMix;
AudioAttribs AudioMasterData;
AudioAttribs AudioScoreData;
AudioAttribs AudioVoiceData;
AudioAttribs AudioSoundData;
AudioAttribs AudioCompData;
AudioAttribs AudioFadeData;
AudioAttribs AudioGroupData2;
AudioAttribs AudioGroupData1;
AudioAttribs * Audio_Global_Levels;
AudioAttribs * AudioVoiceAttribs;
AudioAttribs * AudioScoreAttribs;
AudioAttribs * AudioSoundAttribs;
AudioAttribs * Audio_CompressionAttribs;
AudioAttribs * AudioGroupAttribs2;
AudioAttribs * AudioFadeAttribs;
AudioAttribs * AudioGroupAttribs1;
int AudioServiceBusy;
TimeStamp AudioServiceLast;

// FUNCTION: GAMEMD 0x00406B10
int __fastcall Audio_Init(int enable)
{
	InitAudioTimer();
	AudioAttribsInit(&AudioMasterData);
	Audio_Global_Levels = &AudioMasterData;
	AudioAttribsInit(&AudioScoreData);
	AudioScoreAttribs = &AudioScoreData;
	AudioAttribsInit(&AudioVoiceData);
	AudioVoiceAttribs = &AudioVoiceData;
	AudioAttribsInit(&AudioSoundData);
	AudioSoundAttribs = &AudioSoundData;
	AudioAttribsInit(&AudioCompData);
	Audio_CompressionAttribs = &AudioCompData;
	AudioAttribsInit(&AudioFadeData);
	AudioFadeAttribs = &AudioFadeData;
	AudioAttribsInit(&AudioGroupData2);
	AudioGroupAttribs2 = &AudioGroupData2;
	AudioAttribsInit(&AudioGroupData1);
	AudioGroupAttribs1 = &AudioGroupData1;

	if (enable) {
#ifdef RA2_MODERN_BUILD
		AudioSetUp();
		AudioLoadSystem(AudioSystemDSD);
#else
		AudioSetUp_Call();
		AudioLoadSystem_Call(Audio_SystemDSDHandle);
#endif

		AudioFormat format;
		AudioFormatInit(&format);
		format.Rate = 0x5622;
		format.Compression = AUDIO_COMPRESS_NONE;
		format.Channels = 2;
		format.SampleWidth = 2;
		format.Flags = mAUDIO_FORMAT_PCM;
		AudioFormatUpdate(&format);

		AudioMainDevice = AudioOpenDevice(-1, &format);
		if (!AudioMainDevice || AudioDeviceCreateChannels(AudioMainDevice, 0x10) != 0x10) {
#ifdef RA2_MODERN_BUILD
			if (AudioMainDevice) {
				AudioDeviceDestroy(AudioMainDevice);
				AudioMainDevice = NULL;
			}
#endif
			enable = 0;
		} else {
			Audio_Global_Levels = &AudioMainDevice->Attribs;
			if (CCFileClass("AUDIOMD.MIX").Is_Available(0)) {
				AudioMix = new MixFileClass("AUDIOMD.MIX", &FastKey);
			} else {
				AudioMix = new MixFileClass("AUDIO.MIX", &FastKey);
			}
#ifdef RA2_MODERN_BUILD
			AudioIDX = AudioIDXData::Create("audio", nullptr);
#else
			AudioIDX = AudioIDXData_Create("audio", 0);
#endif
			if (!AudioIDX) {
				enable = 0;
			}
		}
	}

#ifdef RA2_MODERN_BUILD
	AudioStreamerInit();
	if (!AudioEventSetUp(AudioMainDevice, AudioIDX)) {
#else
	AudioStreamerInit_Call();
	if (!AudioEventSetUp_Call(AudioMainDevice, AudioIDX)) {
#endif
		enable = 0;
	}
	Speech_Init();
	Aux_Stream_Init();
	AudioEnabled = enable;
	return 1;
}

// FUNCTION: GAMEMD 0x00406D40
void Audio_Shutdown(void)
{
	if (AudioMainDevice) {
		AudioDeviceStopAllChannels(AudioMainDevice, 1);
	}
	AudioKillAllEvents();
	AudioStreamerStopAllStreams();
	Speech_Shutdown();
	Aux_Stream_Shutdown();
	AudioEventCloseDown();
	AudioStreamerDeinit();
	if (AudioIDX) {
#ifdef RA2_MODERN_BUILD
		AudioIDX->Destroy();
#else
		AudioIDXData_Destroy(AudioIDX);
#endif
		AudioIDX = NULL;
	}
	if (AudioMix) {
		delete AudioMix;
		AudioMix = NULL;
	}
	if (ScoresMix) {
		delete ScoresMix;
		ScoresMix = NULL;
	}
	if (AudioMainDevice) {
#ifdef RA2_MODERN_BUILD
		{
			AudioServiceGuard guard;
			AudioMasterData = AudioMainDevice->Attribs;
			Audio_Global_Levels = &AudioMasterData;
		}
#endif
		AudioDeviceDestroy(AudioMainDevice);
		AudioMainDevice = NULL;
	}
	AudioCloseDown();
}

// FUNCTION: GAMEMD 0x00406DE0
int Audio_Open_Device(void)
{
	AudioFormat format;

#ifdef RA2_MODERN_BUILD
	AudioLoadSystem(AudioSystemDSD);
#else
	AudioLoadSystem_Call(Audio_SystemDSDHandle);
#endif
	AudioFormatInit(&format);
	format.Rate = 0x5622;
	format.Compression = AUDIO_COMPRESS_NONE;
	format.Channels = 2;
	format.SampleWidth = 2;
	format.Flags = mAUDIO_FORMAT_PCM;
	AudioFormatUpdate(&format);

	AudioMainDevice = AudioOpenDevice(-1, &format);
	if (AudioMainDevice && AudioDeviceCreateChannels(AudioMainDevice, 0x10) == 0x10) {
#ifdef RA2_MODERN_BUILD
		{
			AudioServiceGuard guard;
			AudioMainDevice->Attribs = AudioMasterData;
			Audio_Global_Levels = &AudioMainDevice->Attribs;
		}
#endif
		return 1;
	}
#ifdef RA2_MODERN_BUILD
	if (AudioMainDevice) {
		AudioDeviceDestroy(AudioMainDevice);
		AudioMainDevice = NULL;
	}
#endif
	return 0;
}

// FUNCTION: GAMEMD 0x00406E60
void Audio_Close_Device(void)
{
	if (AudioMainDevice) {
#ifdef RA2_MODERN_BUILD
		{
			AudioServiceGuard guard;
			AudioMasterData = AudioMainDevice->Attribs;
			Audio_Global_Levels = &AudioMasterData;
		}
#endif
		AudioDeviceDestroy(AudioMainDevice);
		AudioMainDevice = NULL;
	}
}

// FUNCTION: GAMEMD 0x00406E80
void Audio_Stop_Events(void)
{
	if (AudioMainDevice) {
		AudioDeviceStopAllChannels(AudioMainDevice, 1);
	}
	AudioKillAllEvents();
}

// FUNCTION: GAMEMD 0x00406EA0
void Audio_Pause_Channels(void)
{
	if (AudioMainDevice) {
		AudioDevicePauseAllChannels(AudioMainDevice, 1);
	}
	AudioPauseAllEvents();
	Sound_Pause_All();
}

// FUNCTION: GAMEMD 0x00406EC0
void Audio_Resume_Channels(void)
{
	Sound_Resume_All();
	AudioResumeAllEvents();
	if (AudioMainDevice) {
		AudioDeviceResumeAllChannels(AudioMainDevice, 1);
	}
}

// FUNCTION: GAMEMD 0x00406EE0
void Audio_Stop_All(void)
{
	if (AudioMainDevice) {
		AudioDeviceStopAllChannels(AudioMainDevice, 1);
	}
	AudioKillAllEvents();
	AudioStreamerStopAllStreams();
}

// FUNCTION: GAMEMD 0x00406F00
void Audio_Pause_All(void)
{
#ifdef RA2_MODERN_BUILD
	if (!Is_Chrono_Screen_Effect_Active()) {
#else
	if (!ChronoScreenEffect::Active()) {
#endif
		if (AudioMainDevice) {
			AudioDevicePauseAllChannels(AudioMainDevice, 1);
		}
		AudioPauseAllEvents();
		Sound_Pause_All();
	}
	Theme_Suspend();
	Aux_Stream_Pause();
}

// FUNCTION: GAMEMD 0x00406F40
void Audio_Resume_All(void)
{
	Taunt_Resume();
	Theme_Resume();
	Sound_Resume_All();
	AudioResumeAllEvents();
	if (AudioMainDevice) {
		AudioDeviceResumeAllChannels(AudioMainDevice, 1);
	}
}

// FUNCTION: GAMEMD 0x00406F70
void Audio_Update(void)
{
#ifdef RA2_MODERN_BUILD
	if (!AudioMainDevice) {
		return;
	}
	if (_InterlockedCompareExchange(reinterpret_cast<volatile long *>(&AudioServiceBusy), 1, 0) == 0) {
		TimeStamp now = AudioGetTime();
		if (now - AudioServiceLast > 33) {
			AudioServiceAllEvents();
			Sound_Service();
			Speak_AI();
			Theme.AI();
			Process_Mouse_Unthreaded();
			AudioServiceLast = now;
		}
		_InterlockedExchange(reinterpret_cast<volatile long *>(&AudioServiceBusy), 0);
	}
#else
	if (!AudioServiceBusy && AudioMainDevice) {
		AudioServiceBusy = 1;
		TimeStamp now = AudioGetTime();
		if (now - AudioServiceLast > 33) {
			AudioServiceAllEvents();
			Sound_Service();
			Speak_AI();
			Theme.AI();
			Process_Mouse_Unthreaded();
			AudioServiceLast = now;
		}
		AudioServiceBusy = 0;
	}
#endif
}

// FUNCTION: GAMEMD 0x00407000
int Audio_Device_Available(void)
{
	return AudioMainDevice != NULL;
}

// FUNCTION: GAMEMD 0x00407010
AudioDevice * AudioGetDevice(void)
{
	return AudioMainDevice;
}

// FUNCTION: GAMEMD 0x00407020
void Audio_Focus_Lose(void)
{
	if (!AudioFocusLocks) {
		AudioLoseFocus();
	}
	AudioFocusLocks++;
}

// FUNCTION: GAMEMD 0x00407040
void Audio_Focus_Regain(void)
{
	if (AudioFocusLocks) {
		AudioFocusLocks--;
		if (!AudioFocusLocks) {
			AudioRegainFocus();
		}
	}
}

// FUNCTION: GAMEMD 0x00407060
void AudioLevelFull(AudioLevel * level)
{
	AudioLevelAdjust(level, AUDIO_LEVEL_MAX);
}

// FUNCTION: GAMEMD 0x00407070
void Audio_Level_Fade_To_Zero(AudioLevel * level)
{
	AudioLevelAdjust(level, 0);
}

// FUNCTION: GAMEMD 0x00407080
void AudioLevelFadeTo(AudioLevel * level, int newLevel)
{
	AudioLevelAdjust(level, newLevel);
}

// FUNCTION: GAMEMD 0x00407090
int __fastcall AudioLevelIsFading(AudioLevel * level)
{
#ifdef RA2_MODERN_BUILD
	if (!level) {
		return 0;
	}
	AudioServiceGuard guard;
#endif
	return level->level != level->newLevel;
}

// FUNCTION: GAMEMD 0x004070B0
void __fastcall AudioLevelWaitFade(AudioLevel * level)
{
#ifdef RA2_MODERN_BUILD
	if (!level) {
		return;
	}
	TimeStamp duration;
	{
		AudioServiceGuard guard;
		duration = level->duration;
	}
	TimeStamp end = AudioGetTime() + duration;

	while (AudioLevelIsFading(level) && AudioGetTime() < end) {
		Call_Back();
	}
#else
	TimeStamp end = AudioGetTime() + level->duration;

	while (level->level != level->newLevel && AudioGetTime() < end) {
		Call_Back();
	}
#endif
}

// Unidentified zero-initialized storage bounded by the neighboring retail symbols.
static unsigned char StorageAfterAudioServiceLast[8] = {0};
