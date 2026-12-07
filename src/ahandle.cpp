// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#include "always.h"
#ifdef RA2_MODERN_BUILD
#include "audio.h"
#endif
#include "ahandle.h"
#include <ctype.h>
#include <math.h>
#include "dsaudio.h"
#include "assert.h"
#include "globals.h"
#include "goptions.h"
#include "dbgprint.h"
#include "gametime.h"
#include "vqaplayp.h"
#ifndef DSBCAPS_GETCURRENTPOSITION2
#define DSBCAPS_GETCURRENTPOSITION2	0x00010000
#endif
#ifdef RA2_MODERN_BUILD
#ifndef TIME_KILL_SYNCHRONOUS
#define TIME_KILL_SYNCHRONOUS 0x0100
#endif
#endif

// SYNTHETIC: GAMEMD 0x00411680 SYMBOL
// _$E2

#ifndef RA2_MODERN_BUILD
LPDIRECTSOUND GetDirectSoundObject_Call(void);
#endif
int Audio_Device_Available(void);


Ahandle _handles[Ahandle::MAX_HANDLES];
#ifdef RA2_MODERN_BUILD
static VQAHandleP * _handle_owners[Ahandle::MAX_HANDLES] = {};

static inline Ahandle * Get_Owned_Ahandle(VQAHandleP * vqap)
{
	if (!vqap || vqap->AudioHandleIndex < 0 || vqap->AudioHandleIndex >= Ahandle::MAX_HANDLES) {
		return nullptr;
	}
	Ahandle * handle = &_handles[vqap->AudioHandleIndex];
	if (!handle->Used || _handle_owners[vqap->AudioHandleIndex] != vqap) {
		return nullptr;
	}
	return handle;
}
#endif

bool _restore_primary = false;
WAVEFORMATEX _restore_format;

AHANDLE_CALLBACK_1 _AHandleCallbackFunc1;
AHANDLE_CALLBACK_2 _AHandleCallbackFunc2;

long __cdecl Open_Audio_Handler(VQAHandleP *vqap, AhandleInitParams *params, long);
long __cdecl Close_Audio_Handler(VQAHandleP *vqap);
long __cdecl Start_Audio_Handler(VQAHandleP *vqap);
long __cdecl Stop_Audio_Handler(VQAHandleP *vqap);
long __cdecl Play_Audio_Handler(VQAHandleP *vqap);
long __cdecl Pause_Audio_Handler(VQAHandleP *vqap);
long __cdecl Resume_Audio_Handler(VQAHandleP *vqap);
long __cdecl Load_Audio_Handler(VQAHandleP *vqap, void *buffer, long nbytes);
#ifdef RA2_MODERN_BUILD
void CALLBACK AudioCallback(UINT uTimerID, UINT, DWORD_PTR dwUser, DWORD_PTR, DWORD_PTR);
#else
void CALLBACK AudioCallback(UINT uTimerID, UINT, DWORD dwUser, DWORD, DWORD);
#endif

inline unsigned long Get_Playback_Position(VQAHandle *vqa, Ahandle *audio, VQAConfig *config)
{
	VQAHandleP *vqap = (VQAHandleP *)vqa;

	unsigned long s = audio->SecondaryBufferSize;

	unsigned long dma_diff;
	unsigned long totalbytes;
	DWORD				play_cursor;
	DWORD				write_cursor;

	EnterCriticalSection(&audio->CriticalSection);

	long r = vqap->RepeatedBuffers;
	long l = audio->LastChunkPosition;
	long m = audio->ChunksMovedToAudioBuffer;

	totalbytes = config->HMIBufSize * m;

	if (audio->SecondaryBufferPtr &&
		audio->SecondaryBufferPtr->GetCurrentPosition (&play_cursor, &write_cursor) == S_OK) {
		if (l) {
			totalbytes += play_cursor;
		} else {
			if (play_cursor >= (s / 2)) {
				totalbytes += play_cursor - (s / 2);
			} else {
				if (totalbytes > 0) {
					totalbytes += play_cursor + (s / 2);
				}
			}
		}
	}

	LeaveCriticalSection(&audio->CriticalSection);

	dma_diff = totalbytes - config->HMIBufSize * r;
	if (dma_diff > totalbytes) {
		dma_diff = 0;
	}
	return(dma_diff);
}

inline BOOL Move_HMI_Audio_Block_To_Direct_Sound_Buffer(VQAHandleP *vqap)
{
	Ahandle  	*audio;

	LPVOID		play_buffer_ptr1;
	LPVOID		play_buffer_ptr2;
	DWORD			lock_length1;
	DWORD			lock_length2;
	unsigned		next_fill_pos;
	HRESULT		return_code;

	audio = &_handles[vqap->AudioHandleIndex];
	VQAConfig *config = &vqap->Config;

	if (audio->SecondaryBufferPtr == NULL) {
		return(0);
	}

	next_fill_pos = audio->EndLastAudioChunk;

	return_code= audio->SecondaryBufferPtr->Lock ((DWORD)next_fill_pos,
																	(DWORD)config->HMIBufSize,
																	&play_buffer_ptr1,
																	&lock_length1,
																	&play_buffer_ptr2,
																	&lock_length2,
																	0 );

	if (return_code!=DS_OK) return(FALSE);

	int index = audio->AudioBufReadIndex;

#ifdef RA2_MODERN_BUILD
	if (audio->AudioBuf[index] == NULL) {
		audio->SecondaryBufferPtr->Unlock(play_buffer_ptr1, lock_length1, play_buffer_ptr2, lock_length2);
		return(FALSE);
	}
	if (audio->AudioBufSize[index] > lock_length1) {
		if (play_buffer_ptr1 != NULL && lock_length1 > 0) {
			memcpy((char*)play_buffer_ptr1, audio->AudioBuf[index], lock_length1);
		}
		if (play_buffer_ptr2 != NULL && lock_length2 > 0) {
			unsigned long rem = audio->AudioBufSize[index] - lock_length1;
			memcpy(play_buffer_ptr2, static_cast<char const *>(audio->AudioBuf[index]) + lock_length1,
				rem > lock_length2 ? lock_length2 : rem);
		}
	} else if (play_buffer_ptr1 != NULL && audio->AudioBufSize[index] > 0) {
		memcpy(play_buffer_ptr1, audio->AudioBuf[index], audio->AudioBufSize[index]);
	}
#else
	if (audio->AudioBufSize[index] > lock_length1) {

		memcpy((char*)play_buffer_ptr1, audio->AudioBuf[index], lock_length1);

		if (audio->AudioBufSize[index] - lock_length1 > lock_length2) {
			memcpy(play_buffer_ptr2, audio->AudioBuf[index], lock_length2);
		} else {
			memcpy(play_buffer_ptr2, audio->AudioBuf[index], audio->AudioBufSize[index] - lock_length1);
		}

	} else {
		memcpy(play_buffer_ptr1, audio->AudioBuf[index], audio->AudioBufSize[index]);
	}
#endif

	audio->SecondaryBufferPtr->Unlock(play_buffer_ptr1,
												lock_length1,
												play_buffer_ptr2,
												lock_length2);

	audio->LastChunkPosition = next_fill_pos;
	audio->EndLastAudioChunk = next_fill_pos + audio->AudioBufSize[index];
	if (audio->EndLastAudioChunk >= audio->SecondaryBufferSize) {
		audio->EndLastAudioChunk = 0;
	}

	return(TRUE);
}

// FUNCTION: GAMEMD 0x004116A0
unsigned long __cdecl Timer_Callback_Audio_Handler(VQAHandle *vqa)
{
	VQAHandleP    *vqap = (VQAHandleP *)vqa;
#ifdef RA2_MODERN_BUILD
	if (!Get_Owned_Ahandle(vqap)) {
		return(0);
	}
#endif
	Ahandle       *handle = &_handles[vqap->AudioHandleIndex];
	unsigned long d;
	unsigned long t;

#ifdef RA2_MODERN_BUILD
	{
		bool is_paused = false;
		unsigned long paused_ticks = 0;
		EnterCriticalSection(&handle->CriticalSection);
		is_paused = (handle->Flags & AHANDLEF_IS_PAUSED) != 0;
		paused_ticks = handle->TickCount;
		LeaveCriticalSection(&handle->CriticalSection);
		if (is_paused) {
			DebugString("Ahandle: Paused %ld\n", paused_ticks);
			return(paused_ticks);
		}
	}
#else
	if (handle->Flags & AHANDLEF_IS_PAUSED) {
		DebugString("Ahandle: Paused %ld\n", handle->TickCount);
		return(handle->TickCount);
	}
#endif

	t = Simple_Timer_Callback_Audio_Handler(NULL) - handle->PauseAdjust;

	d = Get_Playback_Position(vqa, handle, &vqap->Config);

	if (d > 0 && d <= handle->LastPlaybackPosition) {
		if (t > handle->LastTimerTick) {
			d = (t - handle->LastTimerTick);
			handle->LastTimerTick = t;
			handle->TickCount += d;
		}
	} else {
		handle->LastPlaybackPosition = d;
		handle->LastTimerTick = t;
#ifdef RA2_MODERN_BUILD
		unsigned long const bytes_per_frame = static_cast<unsigned long>(vqap->Channels) * static_cast<unsigned long>(vqap->BitsPerSample >> 3);
		if (bytes_per_frame == 0 || vqap->SampleRate == 0) {
			return(handle->TickCount);
		}
		handle->TickCount = (VQA_TIMETICKS * (d / bytes_per_frame) / vqap->SampleRate);
#else
		handle->TickCount = (VQA_TIMETICKS * (d / (vqap->Channels * (vqap->BitsPerSample >> 3))) / vqap->SampleRate);
#endif

		if (handle->TickCount >= vqap->Config.LatencyAdjustment) {
			handle->TickCount -= vqap->Config.LatencyAdjustment;
		} else {
			handle->TickCount = 0;
		}
	}
	return(handle->TickCount);
}

// FUNCTION: GAMEMD 0x00411820
long __cdecl Stream_Audio_Handler(VQAHandle *vqa, long action, void *buffer, long nbytes)
{
	VQAHandleP *vqap = (VQAHandleP *)vqa;
	VQAConfig *config;

	long error = VQAERR_NONE;

	switch (action) {

		case VQAAUDIO_INIT:
			config = &vqap->Config;
			config->TimerCallback = Simple_Timer_Callback_Audio_Handler;
			config->RefreshRate = VQA_TIMETICKS;
			break;

		case VQAAUDIO_OPEN:
			error = Open_Audio_Handler((VQAHandleP *)vqa, (AhandleInitParams *)buffer, nbytes);
			break;

		case VQAAUDIO_CLOSE:
			error = Close_Audio_Handler((VQAHandleP *)vqa);
			break;

		case VQAAUDIO_START:
			error = Start_Audio_Handler((VQAHandleP *)vqa);
			break;

		case VQAAUDIO_LOAD:
			error = Load_Audio_Handler((VQAHandleP *)vqa, buffer, nbytes);
			break;

		case VQAAUDIO_PAUSE:
			error = Pause_Audio_Handler((VQAHandleP *)vqa);
			break;

		case VQAAUDIO_PLAY:
			error = Play_Audio_Handler((VQAHandleP *)vqa);
			break;

		case VQAAUDIO_STOP:
			error = Stop_Audio_Handler((VQAHandleP *)vqa);
			break;
	}

	return(error);
}

// FUNCTION: GAMEMD 0x00411B20
long __cdecl Open_Audio_Handler(VQAHandleP *vqap, AhandleInitParams *params, long b)
{
	DSCAPS dscaps;
#ifdef RA2_MODERN_BUILD
	LPDIRECTSOUND sound = static_cast<LPDIRECTSOUND>(GetDirectSoundObject());
#else
	LPDIRECTSOUND sound = GetDirectSoundObject_Call();
#endif

	DebugString("Opening VQ audio handler\n");
	DebugString("Current thread ID is %08x\n", GetCurrentThreadId());

	if (!Audio_Device_Available()) {
#ifdef RA2_MODERN_BUILD
		if (vqap && !Get_Owned_Ahandle(vqap)) {
			vqap->AudioHandleIndex = -1;
		}
#endif
		return(VQAERR_AUDIO);
	}
#ifdef RA2_MODERN_BUILD
	if (!vqap || !params) {
		if (vqap && !Get_Owned_Ahandle(vqap)) {
			vqap->AudioHandleIndex = -1;
		}
		return(VQAERR_AUDIO);
	}
	if (Get_Owned_Ahandle(vqap) != nullptr) {
		return(VQAERR_AUDIO);
	}
#endif

	int index = 0;
	while (index < Ahandle::MAX_HANDLES) {
		if (!_handles[index].Used) {
			break;
		}
		index++;
	}

#ifdef RA2_MODERN_BUILD
	if (index < Ahandle::MAX_HANDLES && b == static_cast<long>(sizeof(AhandleInitParams))) {
#else
	if (index != 1 && b == 16) {
#endif

		VQAConfig *config = &vqap->Config;

		vqap->AudioHandleIndex = index;

		Ahandle *handle = &_handles[index];
		memset(handle, 0, sizeof(*handle));
		handle->Used = TRUE;
#ifdef RA2_MODERN_BUILD
		_handle_owners[index] = vqap;
#endif
		handle->Volume = config->Volume;

		InitializeCriticalSection(&handle->CriticalSection);

		if (config->AudioRate != -1) {
			handle->SampleRate = config->AudioRate;
		} else {
#ifdef RA2_MODERN_BUILD
			if (config->FrameRate != vqap->FrameRate && vqap->FrameRate != 0) {
#else
			if (config->FrameRate != vqap->FrameRate) {
#endif
				handle->SampleRate = params->SampleRate * (unsigned)config->FrameRate / vqap->FrameRate;
			} else {
				handle->SampleRate = params->SampleRate;
			}
		}

		memset(&dscaps, 0, sizeof(dscaps));
		dscaps.dwSize = sizeof(DSCAPS);

#ifdef RA2_MODERN_BUILD
		if (sound != NULL) {
			sound->GetCaps(&dscaps);
		}
#else
		sound->GetCaps(&dscaps);
#endif

		if (dscaps.dwFlags & DSCAPS_EMULDRIVER) {
			DebugString("Ahandle detected emulated sound driver. LatencyAdjustment = %ld ticks\n", config->LatencyAdjustment);
		} else {
			config->LatencyAdjustment = 0;
		}

		handle->Channels = params->Channels;
		handle->BitsPerSample = params->BitsPerSample;
		handle->InitFlags = params->Flags;
#ifdef RA2_MODERN_BUILD
		_AHandleCallbackFunc1 = params->Callback1;
		_AHandleCallbackFunc2 = params->Callback2;
#else
		_AHandleCallbackFunc1 = (AHANDLE_CALLBACK_1)params->Callback1;
		_AHandleCallbackFunc2 = (AHANDLE_CALLBACK_2)params->Callback2;
#endif

		DebugString("Calling timeBeginPeriod\n");
		if (timeBeginPeriod(1000/VQA_TIMETICKS) != TIMERR_NOCANDO) {
			DebugString("Creating VQ audio timer thread\n");
#ifdef RA2_MODERN_BUILD
			EnterCriticalSection(&handle->CriticalSection);
			handle->TimerHandle = timeSetEvent(1000/VQA_TIMETICKS, 1, AudioCallback, reinterpret_cast<DWORD_PTR>(vqap), TIME_PERIODIC | TIME_KILL_SYNCHRONOUS);
			LeaveCriticalSection(&handle->CriticalSection);
#else
			handle->TimerHandle = timeSetEvent ( 1000/VQA_TIMETICKS , 1 , AudioCallback , (DWORD)vqap , TIME_PERIODIC);
#endif
			DebugString("VQ audio handler opened OK\n");
			if (handle->TimerHandle != 0) {
				return(VQAERR_NONE);
			}
#ifdef RA2_MODERN_BUILD
			timeEndPeriod(1000/VQA_TIMETICKS);
			DeleteCriticalSection(&handle->CriticalSection);
			_handle_owners[index] = nullptr;
			handle->Used = false;
			vqap->AudioHandleIndex = -1;
#endif
			return(VQAERR_AUDIO);
		}
#ifdef RA2_MODERN_BUILD
		DeleteCriticalSection(&handle->CriticalSection);
		_handle_owners[index] = nullptr;
		handle->Used = false;
		vqap->AudioHandleIndex = -1;
#endif
	}
#ifdef RA2_MODERN_BUILD
	if (!Get_Owned_Ahandle(vqap)) {
		vqap->AudioHandleIndex = -1;
	}
#endif
	return(VQAERR_AUDIO);
}

// FUNCTION: GAMEMD 0x00411CE0
long __cdecl Close_Audio_Handler(VQAHandleP *vqap)
{
	DebugString("Closing VQ audio handler\n");
#ifdef RA2_MODERN_BUILD
	if (!Get_Owned_Ahandle(vqap)) {
		return(VQAERR_NONE);
	}
#endif

	Ahandle *handle = &_handles[vqap->AudioHandleIndex];

	if (handle->Used == 1) {

		if (handle->SecondaryBufferPtr != NULL) {
			DebugString("Stop_Audio_Handler\n");
			Stop_Audio_Handler(vqap);
		}

		DebugString("Calling timeKillEvent\n");
#ifdef RA2_MODERN_BUILD
		if (handle->TimerHandle != 0) {
			timeKillEvent(handle->TimerHandle);
			handle->TimerHandle = 0;
		}
#else
		timeKillEvent(handle->TimerHandle);
		handle->TimerHandle = 0;
#endif

		DebugString("Calling timeEndPeriod\n");
		timeEndPeriod(1000/VQA_TIMETICKS);

#ifdef RA2_MODERN_BUILD
		_handle_owners[vqap->AudioHandleIndex] = nullptr;
		handle->Used = false;
		vqap->AudioHandleIndex = -1;
#else
		handle->Used = false;
#endif

		DebugString("Deleting the critical section object\n");
		DeleteCriticalSection(&handle->CriticalSection);
	}

	DebugString("VQ audio handler closed OK\n");
	return(VQAERR_NONE);
}

// FUNCTION: GAMEMD 0x00411DF0
long __cdecl Start_Audio_Handler(VQAHandleP *vqap)
{
#ifdef RA2_MODERN_BUILD
	if (!Get_Owned_Ahandle(vqap)) {
		return(VQAERR_AUDIO);
	}
#endif
	VQAConfig *config = &vqap->Config;
	Ahandle *audio = &_handles[vqap->AudioHandleIndex];
#ifdef RA2_MODERN_BUILD
	EnterCriticalSection(&audio->CriticalSection);
	if (audio->Flags & AHANDLEF_IS_PAUSED) {
		LeaveCriticalSection(&audio->CriticalSection);
		return(Play_Audio_Handler(vqap));
	}
#else

	if (audio->Flags & AHANDLEF_IS_PAUSED) {
		return(Play_Audio_Handler(vqap));
	}

	EnterCriticalSection(&audio->CriticalSection);
#endif

	if (audio->SecondaryBufferPtr != NULL){
		audio->SecondaryBufferPtr->Stop();
		audio->SecondaryBufferPtr->Release();
		audio->SecondaryBufferPtr = NULL;
	}

	audio->SecondaryBufferSize = config->HMIBufSize*2;

	memset (&audio->BufferDesc , 0 , sizeof(DSBUFFERDESC));
	audio->BufferDesc.dwSize				= sizeof(DSBUFFERDESC);
	audio->BufferDesc.dwFlags				= DSBCAPS_CTRLVOLUME|DSBCAPS_CTRLPAN|DSBCAPS_CTRLFREQUENCY|DSBCAPS_GETCURRENTPOSITION2;
	audio->BufferDesc.dwBufferBytes		= audio->SecondaryBufferSize;
	audio->BufferDesc.lpwfxFormat 		= (LPWAVEFORMATEX) &audio->DsBuffFormat;
	memset (&audio->DsBuffFormat , 0 , sizeof(WAVEFORMATEX));
	audio->DsBuffFormat.wFormatTag		= WAVE_FORMAT_PCM;
	audio->DsBuffFormat.nSamplesPerSec	= audio->SampleRate;
	audio->DsBuffFormat.nChannels			= audio->Channels;
	audio->DsBuffFormat.wBitsPerSample	= audio->BitsPerSample;
	audio->DsBuffFormat.nBlockAlign		= (short) ((audio->DsBuffFormat.wBitsPerSample/8) * audio->DsBuffFormat.nChannels);
	audio->DsBuffFormat.nAvgBytesPerSec	= audio->DsBuffFormat.nSamplesPerSec * audio->DsBuffFormat.nBlockAlign;

#ifdef RA2_MODERN_BUILD
	if (audio->SecondaryBufferSize > 0 && audio->DsBuffFormat.nBlockAlign > 0 && audio->SampleRate > 0) {
		if (LPDIRECTSOUND sound = static_cast<LPDIRECTSOUND>(GetDirectSoundObject())) {
			sound->CreateSoundBuffer(&audio->BufferDesc, &audio->SecondaryBufferPtr, NULL);
		}
	}
#else
	GetDirectSoundObject_Call()->CreateSoundBuffer (&audio->BufferDesc , &audio->SecondaryBufferPtr , NULL);
#endif

	if (audio->SecondaryBufferPtr == NULL) {
		LeaveCriticalSection(&audio->CriticalSection);
		return(VQAERR_AUDIO);
	}

#ifdef RA2_MODERN_BUILD
	if (_AHandleCallbackFunc1) {
		_AHandleCallbackFunc1(vqap);
		_AHandleCallbackFunc1(vqap);
	}
#else
	_AHandleCallbackFunc1((VQAHandle *)vqap);
	_AHandleCallbackFunc1((VQAHandle *)vqap);
#endif
	audio->AudioBufWriteIndex = 0;
	audio->EndLastAudioChunk = 0;
	audio->ChunksMovedToAudioBuffer = 0;
	audio->SecondaryBufferPtr->SetCurrentPosition (0);
	audio->Volume = (int)(Options.VoiceVolume * 255.0f);

#ifdef RA2_MODERN_BUILD
	audio->SecondaryBufferPtr->SetVolume(AudioGetLogVolume(audio->Volume & 255));
#else
	audio->SecondaryBufferPtr->SetVolume(Convert_HMI_To_Direct_Sound_Volume(audio->Volume & 255));
#endif

	HRESULT return_code = audio->SecondaryBufferPtr->Play(0, 0, DSBPLAY_LOOPING);
	LeaveCriticalSection(&audio->CriticalSection);
	return(return_code == DS_OK ? VQAERR_NONE : VQAERR_AUDIO);
}

inline void Update_Volume(Ahandle *audio)
{
	if (audio != NULL && audio->SecondaryBufferPtr != NULL) {
		if ((double)audio->Volume != Options.VoiceVolume * 256.0f) {
			audio->Volume = (int)(Options.VoiceVolume * 255.0f);
#ifdef RA2_MODERN_BUILD
			audio->SecondaryBufferPtr->SetVolume(AudioGetLogVolume(audio->Volume & 255));
#else
			audio->SecondaryBufferPtr->SetVolume(Convert_HMI_To_Direct_Sound_Volume(audio->Volume & 255));
#endif
		}
	}
}

// FUNCTION: GAMEMD 0x00412000
long __cdecl Load_Audio_Handler(VQAHandleP *vqap, void *buffer, long nbytes)
{
#ifdef RA2_MODERN_BUILD
	if (!Get_Owned_Ahandle(vqap) || nbytes <= 0) {
		return(VQAERR_AUDIO);
	}
#endif
	Ahandle *handle = &_handles[vqap->AudioHandleIndex];

	if (buffer != NULL && nbytes != 0) {
		EnterCriticalSection(&handle->CriticalSection);
		Update_Volume(handle);
		if (handle->AudioBufInUse[handle->AudioBufReadIndex] == TRUE) {
			LeaveCriticalSection(&handle->CriticalSection);
			return(VQAERR_AUDIO);
		}
		int readindex = handle->AudioBufReadIndex;
		handle->AudioBuf[readindex] = buffer;
		handle->AudioBufSize[readindex] = nbytes;
		handle->AudioBufInUse[readindex] = TRUE;
		Move_HMI_Audio_Block_To_Direct_Sound_Buffer(vqap);
		int index = readindex + 1;
		if (index >= Ahandle::MAX_BUFFERS) {
			index = 0;
		}
		handle->AudioBufReadIndex = index;
		LeaveCriticalSection(&handle->CriticalSection);
		return(VQAERR_NONE);
	}
	return(VQAERR_AUDIO);
}

// FUNCTION: GAMEMD 0x00412230
long __cdecl Pause_Audio_Handler(VQAHandleP *vqap)
{
#ifdef RA2_MODERN_BUILD
	if (!Get_Owned_Ahandle(vqap)) {
		return(VQAERR_AUDIO);
	}
#endif
	Ahandle *handle = &_handles[vqap->AudioHandleIndex];

	EnterCriticalSection(&handle->CriticalSection);

	if (handle->Used == true && handle->SecondaryBufferPtr != NULL) {
		handle->SecondaryBufferPtr->Stop();
	}
	handle->Flags |= AHANDLEF_IS_PAUSED;

	LeaveCriticalSection(&handle->CriticalSection);

	return(VQAERR_NONE);
}

// FUNCTION: GAMEMD 0x00412280
long __cdecl Play_Audio_Handler(VQAHandleP *vqap)
{
#ifdef RA2_MODERN_BUILD
	if (!Get_Owned_Ahandle(vqap)) {
		return(VQAERR_AUDIO);
	}
#endif
	Ahandle *handle = &_handles[vqap->AudioHandleIndex];

	long rc;
	if (!handle->Used || handle->SecondaryBufferPtr == NULL) {
		return(VQAERR_AUDIO);
	}

	EnterCriticalSection(&handle->CriticalSection);

	rc = handle->SecondaryBufferPtr->Play(0, 0, DSBPLAY_LOOPING);
	if (rc == S_OK) {
		handle->PauseAdjust = Simple_Timer_Callback_Audio_Handler(NULL) - handle->LastTimerTick;
		DebugString("Ahandle: PauseAdjust %ld\n", handle->PauseAdjust);
		handle->Flags &= ~AHANDLEF_IS_PAUSED;
		rc = VQAERR_NONE;
	} else {
		rc = VQAERR_AUDIO;
	}
	LeaveCriticalSection(&handle->CriticalSection);

	return(rc);
}

// FUNCTION: GAMEMD 0x00412320
long __cdecl Stop_Audio_Handler(VQAHandleP *vqap)
{
#ifdef RA2_MODERN_BUILD
	if (!Get_Owned_Ahandle(vqap)) {
		return(VQAERR_NONE);
	}
#endif
	Ahandle *handle = &_handles[vqap->AudioHandleIndex];

	if (handle->SecondaryBufferPtr != NULL) {
		EnterCriticalSection(&handle->CriticalSection);
#ifdef RA2_MODERN_BUILD
		if (handle->SecondaryBufferPtr != NULL) {
#endif
		handle->SecondaryBufferPtr->Stop();
		handle->SecondaryBufferPtr->Release();
		handle->SecondaryBufferPtr = NULL;
#ifdef RA2_MODERN_BUILD
		}
#endif
		handle->AudioBufReadIndex = 0;
		handle->AudioBufWriteIndex = 0;
		for (int i = 0; i < Ahandle::MAX_BUFFERS; i++) {
			handle->AudioBufInUse[i] = false;
		}

		LeaveCriticalSection(&handle->CriticalSection);
	}
	return(VQAERR_NONE);
}

// FUNCTION: GAMEMD 0x004123A0
#ifdef RA2_MODERN_BUILD
void CALLBACK AudioCallback ( UINT uTimerID, UINT, DWORD_PTR dwUser, DWORD_PTR, DWORD_PTR )
#else
void CALLBACK AudioCallback ( UINT uTimerID, UINT, DWORD dwUser, DWORD, DWORD )
#endif
{
	Ahandle  	*audio;
#ifdef RA2_MODERN_BUILD
	DWORD			play_cursor = 0;
	DWORD			write_cursor = 0;
	HRESULT		return_code;
	bool			buffer_stopped = false;
	DWORD			status = 0;
#else
	DWORD			play_cursor;
	DWORD			write_cursor;
	HRESULT		return_code;
	bool			buffer_stopped = false;
	DWORD			status;
#endif

	VQAHandle *vqa = (VQAHandle *)dwUser;
	VQAHandleP *vqap = (VQAHandleP *)dwUser;
#ifdef RA2_MODERN_BUILD
	if (!Get_Owned_Ahandle(vqap)) {
		return;
	}
#endif

	audio = &_handles[vqap->AudioHandleIndex];

#ifdef RA2_MODERN_BUILD
	if (InterlockedIncrement(&audio->SuspendAudioCallback) != TRUE) {
		InterlockedDecrement(&audio->SuspendAudioCallback);
		return;
	}

	EnterCriticalSection(&audio->CriticalSection);

	if ((audio->Flags & AHANDLEF_IS_PAUSED) || !audio->SecondaryBufferPtr || audio->TimerHandle != uTimerID ||
		_handle_owners[vqap->AudioHandleIndex] != vqap) {
		LeaveCriticalSection(&audio->CriticalSection);
		InterlockedDecrement(&audio->SuspendAudioCallback);
		return;
	}
#else
	if (InterlockedIncrement(&audio->SuspendAudioCallback) != TRUE || (audio->Flags & AHANDLEF_IS_PAUSED)) {
		InterlockedDecrement(&audio->SuspendAudioCallback);
		return;
	}

	EnterCriticalSection(&audio->CriticalSection);

	if (!audio->SecondaryBufferPtr || audio->TimerHandle != uTimerID)  {
		LeaveCriticalSection(&audio->CriticalSection);
		InterlockedDecrement(&audio->SuspendAudioCallback);
		return;
	}
#endif

	return_code = audio->SecondaryBufferPtr->GetStatus(&status);
#ifdef RA2_MODERN_BUILD
	if (return_code != DS_OK || (!(status & DSBSTATUS_PLAYING) && !(status & DSBSTATUS_LOOPING))) {
#else
	if (!(status & DSBSTATUS_PLAYING) && !(status & DSBSTATUS_LOOPING)) {
#endif
		LeaveCriticalSection(&audio->CriticalSection);
		InterlockedDecrement(&audio->SuspendAudioCallback);
		return;
	}

	return_code = audio->SecondaryBufferPtr->GetCurrentPosition (&play_cursor , &write_cursor);
#ifdef RA2_MODERN_BUILD
	if (return_code != DS_OK && return_code != DSERR_BUFFERLOST) {
		LeaveCriticalSection(&audio->CriticalSection);
		InterlockedDecrement(&audio->SuspendAudioCallback);
		return;
	}
#endif

	bool write_more = false;

	if (return_code == DSERR_BUFFERLOST) {
		audio->SecondaryBufferPtr->Restore();
		audio->SecondaryBufferPtr->Stop();
		buffer_stopped = true;
		audio->SecondaryBufferPtr->SetCurrentPosition (0);
		audio->LastChunkPosition = 0;
		audio->EndLastAudioChunk = 0;
		write_more = true;
	}

	if (play_cursor < audio->EndLastAudioChunk){
		write_more = true;
	}else{
		if ((play_cursor >= audio->SecondaryBufferSize / 2) && audio->EndLastAudioChunk==0){
			write_more = true;
		}
	}

	if (write_more == true) {
#ifdef RA2_MODERN_BUILD
		if (_AHandleCallbackFunc2) {
			_AHandleCallbackFunc2(vqap, audio->AudioBuf[audio->AudioBufWriteIndex]);
		}
#else
		_AHandleCallbackFunc2((VQAHandle *)vqa, audio->AudioBuf[audio->AudioBufWriteIndex]);
#endif
		audio->ChunksMovedToAudioBuffer++;
		int index = audio->AudioBufWriteIndex + 1;
		if (index >= Ahandle::MAX_BUFFERS) {
			index = 0;
		}
		audio->AudioBufInUse[audio->AudioBufWriteIndex] = FALSE;
#ifdef RA2_MODERN_BUILD
		if (_AHandleCallbackFunc1) {
			_AHandleCallbackFunc1(vqap);
		}
#else
		_AHandleCallbackFunc1((VQAHandle *)vqa);
#endif

		if (audio->AudioBufInUse[index]) {
			audio->AudioBufWriteIndex = index;
		}

		if (buffer_stopped == true) {
			audio->SecondaryBufferPtr->Play(0,0,DSBPLAY_LOOPING);
		}
	}
	LeaveCriticalSection(&audio->CriticalSection);
	InterlockedDecrement(&audio->SuspendAudioCallback);
}

// FUNCTION: GAMEMD 0x00412540
unsigned long __cdecl Simple_Timer_Callback_Audio_Handler(VQAHandle *vqa)
{
	return(Get_Game_Time_50());
}

// FUNCTION: GAMEMD 0x00412550
void Pause_All_Audio_Handler(void)
{
	for (int i = 0; i < Ahandle::MAX_HANDLES; i++) {
		Ahandle *handle = &_handles[i];
		if (handle->Used == true && handle->SecondaryBufferPtr != NULL) {
			EnterCriticalSection(&handle->CriticalSection);

			handle->SecondaryBufferPtr->Stop();
			handle->Flags |= AHANDLEF_IS_PAUSED;

			LeaveCriticalSection(&handle->CriticalSection);
		}
	}
}

// FUNCTION: GAMEMD 0x004125A0
void Resume_All_Audio_Handler(void)
{
	for (int i = 0; i < Ahandle::MAX_HANDLES; i++) {
		Ahandle *handle = &_handles[i];
		if (handle->Used == true && handle->SecondaryBufferPtr != NULL) {
			EnterCriticalSection(&handle->CriticalSection);

			handle->SecondaryBufferPtr->Play(0, 0, DSBPLAY_LOOPING);
			handle->Flags &= ~AHANDLEF_IS_PAUSED;

			LeaveCriticalSection(&handle->CriticalSection);
		}
	}
}
// FUNCTION: GAMEMD 0x004125F0
long __cdecl Lock_Audio_Handler(void)
{

	return(1);
}

// FUNCTION: GAMEMD 0x00412600
long __cdecl Unlock_Audio_Handler(void)
{

	return(1);
}


// FUNCTION: GAMEMD 0x00412610
int ahtoi(const char *str)
{
	int integer = 0;
	while (str) {
		if (!isxdigit(*str)) {
			break;
		}
		char ch = *str;

		integer *= 16;
		str++;

		if (ch >= '0' && ch <= '9') {
			integer += ch - '0';
		} else {
			integer += toupper(ch) - ('A' - 10);
		}
	}
	return(integer);
}
