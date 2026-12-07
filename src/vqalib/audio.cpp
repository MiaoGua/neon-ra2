// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#include	"vqaplayp.h"
#include	<stdio.h>
#include	<memory.h>
#include	"ahandle.h"
#include	"vqamem.h"
#ifdef RA2_MODERN_BUILD
// Leaf lock protecting VQAAudio ring state; never invoke AudioHandler or StreamHandler while held.
static CRITICAL_SECTION & VQA_AudioLockObject(void)
{
	struct LockHolder {
		CRITICAL_SECTION cs;
		LockHolder() { InitializeCriticalSection(&cs); }
	};
	static LockHolder holder;
	return holder.cs;
}

void __cdecl VQA_AudioLock(void)
{
	EnterCriticalSection(&VQA_AudioLockObject());
}

void __cdecl VQA_AudioUnlock(void)
{
	LeaveCriticalSection(&VQA_AudioLockObject());
}

namespace {
struct VQAAudioLockGuard
{
	VQAAudioLockGuard() { VQA_AudioLock(); }
	~VQAAudioLockGuard() { VQA_AudioUnlock(); }
	VQAAudioLockGuard(VQAAudioLockGuard const &) = delete;
	VQAAudioLockGuard & operator=(VQAAudioLockGuard const &) = delete;
};
}
#endif

// FUNCTION: GAMEMD 0x007BD170
long VQA_OpenAudio(VQAHandleP *vqap)
{
	VQAAudio *audio;
	long          rc;

#ifdef RA2_MODERN_BUILD
	if (!vqap || !vqap->Config.AudioHandler) {
		return(VQAERR_AUDIO);
	}
#endif
	audio = &vqap->Audio;

	if (audio->Buffer == NULL) {
		return(VQAERR_AUDIO);
	}

#ifdef RA2_MODERN_BUILD
	{
		VQAAudioLockGuard lock;
		audio->Block1 = 0;
		audio->Block2 = -1;
		audio->BufferPosition = 0;
		vqap->RepeatedBuffers = 0;
	}
	AhandleInitParams params{};
#else
	audio->Block1 = 0;
	audio->Block2 = -1;
	audio->BufferPosition = 0;
	vqap->RepeatedBuffers = 0;

	AhandleInitParams params;
#endif
	params.SampleRate = vqap->SampleRate;
	params.Channels = vqap->Channels;
	params.BitsPerSample = vqap->BitsPerSample;
	params.Callback1 = VQA_AudioFillCallback;
	params.Callback2 = VQA_AudioDoneCallback;

	rc = vqap->Config.AudioHandler((VQAHandle *)vqap, VQAAUDIO_OPEN, &params, sizeof(params));
	if (rc >= VQAERR_OK || rc == VQAERR_NONE) {
#ifdef RA2_MODERN_BUILD
		VQAAudioLockGuard lock;
#endif
		if ((audio->Flags & VQAAUDF_MODLOCKED) == 0) {
			audio->Flags |= VQAAUDF_MODLOCKED;
		}
		return(VQAERR_NONE);
	}
	return(rc);
}

// FUNCTION: GAMEMD 0x007BD210
void VQA_CloseAudio(VQAHandleP *vqap)
{
	VQAAudio *audio;

#ifdef RA2_MODERN_BUILD
	if (!vqap || !vqap->Config.AudioHandler) {
		return;
	}
	audio = &vqap->Audio;
	bool is_playing = false;
	{
		VQAAudioLockGuard lock;
		is_playing = (audio->Flags & VQAAUDF_ISPLAYING) != 0;
	}
	if (is_playing) {
		VQA_StopAudio(vqap);
	}
	vqap->Config.AudioHandler((VQAHandle *)vqap, VQAAUDIO_CLOSE, NULL, NULL);
	{
		VQAAudioLockGuard lock;
		if ((audio->Flags & VQAAUDF_MODLOCKED) != 0) {
			audio->Flags &= ~VQAAUDF_MODLOCKED;
		}
	}
#else
	audio = &vqap->Audio;

	if (audio->Flags & VQAAUDF_ISPLAYING) {
		VQA_StopAudio(vqap);
	}
	vqap->Config.AudioHandler((VQAHandle *)vqap, VQAAUDIO_CLOSE, NULL, NULL);

	if ((audio->Flags & VQAAUDF_MODLOCKED) == 1) {
		audio->Flags &= ~VQAAUDF_MODLOCKED;
	}
#endif
}

// FUNCTION: GAMEMD 0x007BD270
void VQA_StartAudio(VQAHandleP *vqap)
{
	VQAAudio *audio;

#ifdef RA2_MODERN_BUILD
	if (!vqap || !vqap->Config.AudioHandler) {
		return;
	}
	audio = &vqap->Audio;
	long rc = vqap->Config.AudioHandler((VQAHandle *)vqap, VQAAUDIO_START, NULL, NULL);
	if (rc >= VQAERR_OK || rc == VQAERR_NONE) {
		VQAAudioLockGuard lock;
		audio->Flags |= VQAAUDF_ISPLAYING;
	}
#else
	audio = &vqap->Audio;

	vqap->Config.AudioHandler((VQAHandle *)vqap, VQAAUDIO_START, NULL, NULL);
	audio->Flags |= VQAAUDF_ISPLAYING;
#endif
}

// FUNCTION: GAMEMD 0x007BD290
void VQA_PauseAudio(VQAHandleP *vqap)
{
#ifdef RA2_MODERN_BUILD
	if (!vqap || !vqap->Config.AudioHandler) {
		return;
	}
	vqap->Config.AudioHandler((VQAHandle *)vqap, VQAAUDIO_PAUSE, NULL, NULL);
	{
		VQAAudioLockGuard lock;
		vqap->Audio.Flags &= ~VQAAUDF_ISPLAYING;
	}
#else
	vqap->Config.AudioHandler((VQAHandle *)vqap, VQAAUDIO_PAUSE, NULL, NULL);
	vqap->Audio.Flags &= ~VQAAUDF_ISPLAYING;
#endif
}

// FUNCTION: GAMEMD 0x007BD2B0
void VQA_StopAudio(VQAHandleP *vqap)
{
#ifdef RA2_MODERN_BUILD
	if (!vqap || !vqap->Config.AudioHandler) {
		return;
	}
	vqap->Config.AudioHandler((VQAHandle *)vqap, VQAAUDIO_STOP, NULL, NULL);
	{
		VQAAudioLockGuard lock;
		vqap->Audio.Flags &= ~VQAAUDF_ISPLAYING;
	}
#else
	vqap->Config.AudioHandler((VQAHandle *)vqap, VQAAUDIO_STOP, NULL, NULL);
	vqap->Audio.Flags &= ~VQAAUDF_ISPLAYING;
#endif
}

// FUNCTION: GAMEMD 0x007BD2D0
long CopyAudio(VQAHandleP *vqap)
{
	VQAAudio  *audio;
	VQAConfig *config;
	VQALoader *loader;

	unsigned long startblock;
	unsigned long endblock;
	unsigned long len1,len2;
	unsigned long i;

	unsigned char *tempbuf;
	unsigned long tempbuflen;

#ifdef RA2_MODERN_BUILD
	if (!vqap) {
		return(VQAERR_AUDIO);
	}
	VQAAudioLockGuard lock;
#endif
	audio = &vqap->Audio;
	config = &vqap->Config;
	loader = &vqap->Loader;

	#if(VQAVOC_ON && VQAAUDIO_ON)
	if (((config->OptionFlags & VQAOPTF_AUDIO) == 0) || (vqap->vocfh != -1)
			|| (audio->Buffer == NULL) || (audio->TempBufLen == 0)) {
	#else
	if (((config->OptionFlags & VQAOPTF_AUDIO) == 0) || (audio->Buffer == NULL)
			|| (audio->TempBufLen == 0)) {
	#endif

		return(VQAERR_NONE);
	}

#ifdef RA2_MODERN_BUILD
	if (!audio->TempBuf || !audio->IsLoaded || config->HMIBufSize <= 0 || config->AudioBufSize <= 0 || audio->NumAudBlocks == 0) {
		return(VQAERR_AUDIO);
	}
	if (audio->BufferOffset >= audio->TempBufLen) {
		audio->TempBufLen = 0;
		audio->BufferOffset = 0;
		return(VQAERR_NONE);
	}
	unsigned long const aud_buf_size = static_cast<unsigned long>(config->AudioBufSize);
	unsigned long const hmi_buf_size = static_cast<unsigned long>(config->HMIBufSize);
	tempbuf = audio->TempBuf + audio->BufferOffset;
	tempbuflen = audio->TempBufLen - audio->BufferOffset;
	if (tempbuflen > aud_buf_size || audio->AudBufPos >= aud_buf_size) {
		return(VQAERR_NOBUFFER);
	}
	startblock = audio->AudBufPos / hmi_buf_size;
	if (startblock >= audio->NumAudBlocks) {
		startblock = audio->NumAudBlocks - 1;
	}
	endblock = (audio->AudBufPos + tempbuflen) / hmi_buf_size;
	if (endblock >= audio->NumAudBlocks) {
		endblock %= audio->NumAudBlocks;
	}
	if (audio->IsLoaded[endblock] == 1) {
		loader->WaitsOnAudio++;
		return(VQAERR_SLEEPING);
	}
	if (audio->AudBufPos + tempbuflen < aud_buf_size && startblock <= endblock) {
		memcpy((audio->Buffer + audio->AudBufPos), tempbuf, tempbuflen);
		audio->AudBufPos += tempbuflen;
		audio->TempBufLen = 0;
		audio->BufferOffset = 0;
		for (i = startblock; i < endblock && i < audio->NumAudBlocks; i++) {
			audio->IsLoaded[i] = 1;
		}
	} else {
		len1 = aud_buf_size - audio->AudBufPos;
		if (len1 > tempbuflen) {
			len1 = tempbuflen;
		}
		len2 = tempbuflen - len1;
		memcpy((audio->Buffer + audio->AudBufPos), tempbuf, len1);
		if (len2 > 0) {
			memcpy(audio->Buffer, tempbuf + len1, len2);
		}
		audio->AudBufPos = len2;
		audio->TempBufLen = 0;
		audio->BufferOffset = 0;
		for (i = startblock; i < audio->NumAudBlocks; i++) {
			audio->IsLoaded[i] = 1;
		}
		for (i = 0; i < endblock && i < audio->NumAudBlocks; i++) {
			audio->IsLoaded[i] = 1;
		}
	}
	return(VQAERR_NONE);
#else
	tempbuf = audio->TempBuf + audio->BufferOffset;
	tempbuflen = audio->TempBufLen - audio->BufferOffset;

	startblock = (audio->AudBufPos / config->HMIBufSize);
	endblock = (audio->AudBufPos + tempbuflen) / config->HMIBufSize;

	if (endblock >= audio->NumAudBlocks) {
		endblock -= audio->NumAudBlocks;
	}

	if (audio->IsLoaded[endblock] == 1) {
		loader->WaitsOnAudio++;
		return(VQAERR_SLEEPING);
	}

	if (startblock <= endblock) {
		memcpy((audio->Buffer + audio->AudBufPos), tempbuf,
				tempbuflen);

		audio->AudBufPos += tempbuflen;

		audio->TempBufLen = 0;

		audio->BufferOffset = 0;

		for (i = startblock; i < endblock; i++) {
			audio->IsLoaded[i] = 1;
		}

	} else {
		len1 = config->AudioBufSize - audio->AudBufPos;

		len2 = tempbuflen - len1;

		memcpy((audio->Buffer + audio->AudBufPos), tempbuf, len1);

		memcpy(audio->Buffer, tempbuf + len1, len2);

		audio->AudBufPos = len2;

		audio->TempBufLen = 0;

		audio->BufferOffset = 0;

		for (i = startblock; i < audio->NumAudBlocks; i++) {
			audio->IsLoaded[i] = 1;
		}

		for (i = 0; i < endblock; i++) {
			audio->IsLoaded[i] = 1;
		}
	}

	return(VQAERR_NONE);
#endif
}

// FUNCTION: GAMEMD 0x007BD470
long __cdecl VQA_AudioFillCallback(VQAHandleP *vqap)
{
	VQAAudio *audio;
	VQAConfig *config;

#ifdef RA2_MODERN_BUILD
	if (!vqap) {
		return(0);
	}
	audio = &vqap->Audio;
	config = &vqap->Config;
	long size = config->HMIBufSize;
	void * load_buf = NULL;
	{
		VQAAudioLockGuard lock;
		if ((audio->Flags & VQAAUDF_ISDONE) || size <= 0 || config->AudioBufSize < size ||
			audio->NumAudBlocks == 0 || !audio->IsLoaded || !audio->BlockRepeats) {
			return(0);
		}
		long pos = audio->BufferPosition;
		unsigned long block = audio->Block1;
		if (block >= audio->NumAudBlocks) {
			block = 0;
		}

		if (config->OptionFlags & VQAOPTF_WAITFILL) {
			unsigned long nblock = block + 1;
			if (nblock >= audio->NumAudBlocks) {
				nblock = 0;
			}
			if (!(audio->Flags & VQAAUDF_ISENDOFFILE)) {
				if (audio->IsLoaded[nblock] == 0) {
					audio->Flags |= VQAAUDF_ISSTARVED;
				}
			}
		}

		bool repeating = false;
		if (audio->IsLoaded[block] == 1) {
			if (audio->Block2 == static_cast<unsigned long>(-1)) {
				audio->Block2 = block;
				audio->PlayPosition = pos;
			}
			audio->BlockRepeats[block] = 0;
			block++;
			long npos = pos + size;
			if (npos >= config->AudioBufSize || block >= audio->NumAudBlocks) {
				npos = 0;
				block = 0;
			}
			audio->BufferPosition = npos;
			audio->Block1 = block;
		} else {
			if (audio->Flags & VQAAUDF_ISENDOFFILE) {
				audio->Flags |= VQAAUDF_ISDONE;
				if (pos >= 0 && static_cast<unsigned long>(pos) < audio->AudBufPos) {
					size = static_cast<long>(audio->AudBufPos - static_cast<unsigned long>(pos));
					if (size > config->HMIBufSize) {
						size = config->HMIBufSize;
					}
				} else {
					size = 0;
				}
			} else {
				audio->Flags |= VQAAUDF_ISREPEATING;
				repeating = true;
				vqap->RepeatedBuffers++;
				pos -= size;
				if (pos < 0 || block == 0) {
					pos = config->AudioBufSize - size;
					block = audio->NumAudBlocks - 1;
				} else {
					block--;
				}
				audio->BlockRepeats[block]++;
			}
		}

		if (size > 0) {
			if (repeating) {
				load_buf = audio->HMIBuffer;
			} else if (audio->Buffer && pos >= 0 && pos + size <= config->AudioBufSize) {
				load_buf = audio->Buffer + pos;
			} else {
				size = 0;
			}
		}
	}

	if (size > 0 && load_buf != NULL && config->AudioHandler != NULL) {
		config->AudioHandler((VQAHandle *)vqap, VQAAUDIO_LOAD, load_buf, size);
	}
	return(size);
#else
	audio = &vqap->Audio;
	config = &vqap->Config;

	long size = config->HMIBufSize;

	if (audio->Flags & VQAAUDF_ISDONE) {
		return(0);
	}

	long pos = audio->BufferPosition;
	unsigned long block = audio->Block1;

	if (config->OptionFlags & VQAOPTF_WAITFILL) {
		long nblock = block + 1;
		if ((unsigned)nblock >= audio->NumAudBlocks) {
			nblock = 0;
		}
		if (!(audio->Flags & VQAAUDF_ISENDOFFILE)) {
			if (audio->IsLoaded[nblock] == 0) {
				audio->Flags |= VQAAUDF_ISSTARVED;
			}
		}
	}

	bool repeating = false;
	if (audio->IsLoaded[block] == 1) {
		if (audio->Block2 == -1) {
			audio->Block2 = block;
			audio->PlayPosition = pos;
		}
		audio->BlockRepeats[block] = 0;
		block++;
		long npos = pos + size;
		if (npos >= config->AudioBufSize) {
			npos = 0;
			block = 0;
		}
		audio->BufferPosition = npos;
		audio->Block1 = block;
	} else {
		if (audio->Flags & VQAAUDF_ISENDOFFILE) {
			audio->Flags |= VQAAUDF_ISDONE;

			if ((unsigned)pos < audio->AudBufPos) {
				size = audio->AudBufPos - pos;
			} else {
				size = 0;
			}

		} else {
			audio->Flags |= VQAAUDF_ISREPEATING;
			repeating = true;

			vqap->RepeatedBuffers++;

			pos -= size;

			block--;

			if (pos < 0) {
				pos = config->AudioBufSize - size;
				block = audio->NumAudBlocks - 1;
			}

			audio->BlockRepeats[block]++;
		}
	}

	if (size > 0) {
		if (repeating == true) {
			config->AudioHandler((VQAHandle *)vqap, VQAAUDIO_LOAD, audio->HMIBuffer, size);
		} else {
			config->AudioHandler((VQAHandle *)vqap, VQAAUDIO_LOAD, audio->Buffer + pos, size);
		}
	}
	return(size);
#endif
}

// FUNCTION: GAMEMD 0x007BD5C0
#ifdef RA2_MODERN_BUILD
long __cdecl VQA_AudioDoneCallback(VQAHandleP *vqap, void *buffer)
#else
long __cdecl VQA_AudioDoneCallback(VQAHandleP *vqap, unsigned long buffer)
#endif
{
	VQAConfig *config;
	VQAAudio *audio;
	unsigned long  block;

#ifdef RA2_MODERN_BUILD
	if (!vqap) {
		return(VQAERR_AUDSYNC);
	}
	VQAAudioLockGuard lock;
#endif
	audio = &vqap->Audio;
	config = &vqap->Config;

#ifdef RA2_MODERN_BUILD
	if ((audio->Buffer && buffer == audio->Buffer + audio->PlayPosition) || buffer == audio->HMIBuffer) {
#else
	if ((void *)buffer == audio->Buffer + audio->PlayPosition || (void *)buffer == audio->HMIBuffer) {
#endif
		block = audio->Block2;

#ifdef RA2_MODERN_BUILD
		if (block != static_cast<unsigned long>(-1) && audio->BlockRepeats &&
			(audio->NumAudBlocks > 0 ? block < audio->NumAudBlocks : block == 0)) {
#else
		if (block != -1) {
#endif
			if (!audio->BlockRepeats[block]) {
#ifdef RA2_MODERN_BUILD
				if (!audio->IsLoaded || block >= audio->NumAudBlocks) {
					return(VQAERR_BADBLOCK);
				}
#endif
				audio->IsLoaded[block] = 0;

				block++;

				if (block >= audio->NumAudBlocks) {
					block = 0;
				}

				if (audio->IsLoaded[block] == 1) {
					audio->PlayPosition += config->HMIBufSize;

					if (audio->PlayPosition >= (unsigned)config->AudioBufSize) {
						audio->PlayPosition = 0;
					}
					audio->Block2 = block;
				} else {
					audio->Block2 = -1;
				}

			} else {
				audio->BlockRepeats[block]--;
			}
			return(VQAERR_NONE);
		}
		return(VQAERR_BADBLOCK);
	}
	return(VQAERR_AUDSYNC);
}
