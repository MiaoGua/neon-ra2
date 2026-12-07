// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#include "always.h"
#include "geometry.h"
#include "voc.h"
#include "_mixfile.h"
#include "_rect.h"
#include "_tactica.h"
#include "ccini.h"
#include "dsaudio.h"
#include "globals.h"
#include "goptions.h"
#include "mixfile.h"
#include "tactical.h"
#include "ini.h"
#include "vector.h"
#include "vox.h"
#include "audplay.h"
#include <objidl.h>
#include <math.h>
#include <string.h>
#include <stdio.h>

// SYNTHETIC: GAMEMD 0x00752020 SYMBOL
// _$E2
// SYNTHETIC: GAMEMD 0x00752050 SYMBOL
// _$E5
// SYNTHETIC: GAMEMD 0x00752070 SYMBOL
// _$E8
// SYNTHETIC: GAMEMD 0x00752090 SYMBOL
// _$E11
// SYNTHETIC: GAMEMD 0x007520B0 SYMBOL
// _$E14
// SYNTHETIC: GAMEMD 0x007520D0 SYMBOL
// _$E17
// SYNTHETIC: GAMEMD 0x007520F0 SYMBOL
// _$E20
// SYNTHETIC: GAMEMD 0x00752130 SYMBOL
// _$E23
// SYNTHETIC: GAMEMD 0x00752160 SYMBOL
// _$E26
// SYNTHETIC: GAMEMD 0x00752190 SYMBOL
// _$E29
// SYNTHETIC: GAMEMD 0x007521C0 SYMBOL
// _$E32
// SYNTHETIC: GAMEMD 0x007521D0 SYMBOL
// _$E35
// SYNTHETIC: GAMEMD 0x007521F0 SYMBOL
// _$E38

// SYNTHETIC: GAMEMD 0x00752210 SYMBOL
// _$E69
// SYNTHETIC: GAMEMD 0x00752250 SYMBOL
// _$E67
DynamicVectorClass<VoxClass *> VoxArray;

extern int Audio_Device_Available(void);
extern AudioDevice * AudioGetDevice(void);
extern unsigned __int64 __fastcall AudioGetTime(void);
#ifdef RA2_MODERN_BUILD
extern bool __fastcall AudioStreamerIsBusy(AudioStreamer * as);
extern bool __fastcall AudioStreamerIsLocked(AudioStreamer const * as);
#endif

#ifdef RA2_MODERN_BUILD
struct VoxNode : ListNode
#else
struct VoxNode : SoundLink
#endif
{
	VoxClass * Vox;
	int Unused;
	int Priority;
	int Type;
	int Id;
};

extern volatile int Vox_SpeechHoldCount;
extern volatile int Vox_SpeechSuspendCount;
#ifdef RA2_MODERN_BUILD
extern ListHead Vox_QueuedInterrupts;
extern ListHead Vox_CriticalSpeechQueue;
extern ListHead Vox_SpeechQueuesByPriority[4];
#else
extern SoundLink Vox_QueuedInterrupts;
extern SoundLink Vox_CriticalSpeechQueue;
extern SoundLink Vox_SpeechQueuesByPriority[4];
#endif
extern VoxNode * Vox_PendingSpeech;
extern int Vox_SpeechQueuesInitialized;
extern int Vox_NextSpeechId;
extern VoxClass * Vox_CurrentSpeech;
extern int Vox_EVAIndex;
extern AudioStreamer * Vox_SpeechStreamer;
extern unsigned __int64 Vox_SpeechRepeatDelay;
extern int Vox_CurrentSpeechType;
extern int Vox_CurrentSpeechPriority;
#ifndef RA2_MODERN_BUILD
extern char Init_DebugQuietByte;
#endif
extern AudioAttribs * AudioVoiceAttribs;
extern AudioAttribs * AudioGroupAttribs2;
void Flush_Speech(void);
VoxNode * __fastcall Speech_Find(VoxClass * vox);
void __fastcall Speech_Enqueue(VoxClass * vox, int type, int priority);
void Speak_AI(void);

// FUNCTION: GAMEMD 0x00752290
int Speech_Init(void)
{
	Vox_SpeechHoldCount = 0;
	Vox_SpeechSuspendCount = 0;
	for (int i = 0; i < 4; i++) {
#ifdef RA2_MODERN_BUILD
		ListInit(&Vox_SpeechQueuesByPriority[i]);
#else
		Vox_SpeechQueuesByPriority[i].ListInit();
#endif
	}
#ifdef RA2_MODERN_BUILD
	ListInit(&Vox_CriticalSpeechQueue);
	ListInit(&Vox_QueuedInterrupts);
#else
	Vox_CriticalSpeechQueue.ListInit();
	Vox_QueuedInterrupts.ListInit();
#endif
	Vox_PendingSpeech = NULL;
	Vox_SpeechQueuesInitialized = 1;
	if (!Vox_SpeechStreamer) {
		Vox_SpeechStreamer = AudioStreamerCreate(AudioGetDevice(), 3000);
		if (!Vox_SpeechStreamer) {
			return 0;
		}
	}
	AudioStreamerSetName(Vox_SpeechStreamer, "EVA Stream");
	AudioStreamerSetAttribs(Vox_SpeechStreamer, AudioVoiceAttribs);
	AudioStreamerSetFadeAttribs(Vox_SpeechStreamer, AudioGroupAttribs2);
	return 1;
}

// FUNCTION: GAMEMD 0x00752340
void Speech_Shutdown(void)
{
	Flush_Speech();
	if (Vox_SpeechStreamer) {
		AudioStreamerStop(Vox_SpeechStreamer);
		AudioStreamerDestroy(Vox_SpeechStreamer);
		Vox_SpeechStreamer = NULL;
	}
}

static inline VoxClass * Release_Vox_Node(VoxNode * node, bool cancel, int * type = NULL, int * priority = NULL)
{
	VoxClass * vox = node->Vox;
	if (cancel) {
		vox->State = 2;
	}
	if (type != NULL) {
		*type = node->Type;
	}
	if (priority != NULL) {
		*priority = node->Priority;
	}
	delete node;
	return vox;
}

// FUNCTION: GAMEMD 0x00752370
void Flush_Speech(void)
{
	if (!Vox_SpeechQueuesInitialized) {
		return;
	}
	if (Vox_PendingSpeech) {
		Vox_PendingSpeech->Vox->State = 2;
		delete Vox_PendingSpeech;
		Vox_PendingSpeech = NULL;
	}
	VoxNode * node;
#ifdef RA2_MODERN_BUILD
	while ((node = (VoxNode *)ListFirstItem(&Vox_CriticalSpeechQueue)) != NULL) {
		ListNodeRemove(node);
#else
	while ((node = (VoxNode *)Vox_CriticalSpeechQueue.ListFirstItem()) != NULL) {
		node->ListNodeRemove();
#endif
		Release_Vox_Node(node, true);
	}
#ifdef RA2_MODERN_BUILD
	while ((node = (VoxNode *)ListFirstItem(&Vox_QueuedInterrupts)) != NULL) {
		ListNodeRemove(node);
#else
	while ((node = (VoxNode *)Vox_QueuedInterrupts.ListFirstItem()) != NULL) {
		node->ListNodeRemove();
#endif
		Release_Vox_Node(node, true);
	}
	for (int i = 0; i < 4; i++) {
#ifdef RA2_MODERN_BUILD
		while ((node = (VoxNode *)ListFirstItem(&Vox_SpeechQueuesByPriority[i])) != NULL) {
			ListNodeRemove(node);
#else
		while ((node = (VoxNode *)Vox_SpeechQueuesByPriority[i].ListFirstItem()) != NULL) {
			node->ListNodeRemove();
#endif
			Release_Vox_Node(node, true);
		}
	}
}

// FUNCTION: GAMEMD 0x00752460
char const * __fastcall Speech_Name(int index)
{
	if (index != -1 && index >= 0 && index < VoxArray.Count()) {
		return (char const *)VoxArray[index];
	}
	return "none";
}

// FUNCTION: GAMEMD 0x00752480
void VoxClass::PlayIndex(int index, int a, int b)
{
	if (Vox_SpeechStreamer && index >= 0 && index < VoxArray.Count() && !Vox_SpeechHoldCount) {
		VoxClass * vox = VoxArray[index];
		if (vox != Vox_CurrentSpeech) {
			if (a == -1) {
				a = vox->Type;
			}
			if (b == -1) {
				b = vox->Priority;
			}
			if (Vox_CurrentSpeech && a == 2) {
				VoxNode * node;
#ifdef RA2_MODERN_BUILD
				while ((node = (VoxNode *)ListFirstItem(&Vox_QueuedInterrupts)) != NULL) {
					ListNodeRemove(node);
#else
				while ((node = (VoxNode *)Vox_QueuedInterrupts.ListFirstItem()) != NULL) {
					node->ListNodeRemove();
#endif
					Release_Vox_Node(node, true);
				}
				if (Vox_CurrentSpeech) {
					Vox_CurrentSpeech->State = 2;
					Vox_CurrentSpeech = NULL;
				}
				if (Vox_SpeechStreamer) {
					AudioStreamerStop(Vox_SpeechStreamer);
				}
				Flush_Speech();
				Vox_SpeechRepeatDelay = 0;
			}
			VoxNode * found = Speech_Find(vox);
			if (!found || found->Type != a) {
				Speech_Enqueue(vox, a, b);
			}
#ifdef RA2_MODERN_BUILD
			if (!AudioStreamerIsBusy(Vox_SpeechStreamer)) {
				Speak_AI();
			}
#else
			Speak_AI();
#endif
		}
	}
}

// FUNCTION: GAMEMD 0x00752590
void __fastcall Speech_Enqueue(VoxClass * vox, int type, int priority)
{
#ifdef RA2_MODERN_BUILD
	if (!vox) {
		return;
	}
	if (priority < 0) {
		priority = 0;
	} else if (priority > 3) {
		priority = 3;
	}
	VoxNode * node = new VoxNode;
	ListNodeInit(node);
#else
	VoxNode * node = (VoxNode *)operator new(0x20);
	node->ListNodeInit();
#endif
	node->Vox = vox;
	node->Priority = priority;
	node->Type = type;
	node->Id = Vox_NextSpeechId % 100;
	Vox_NextSpeechId++;
	vox->State = 1;
	if (type == 3) {
#ifdef RA2_MODERN_BUILD
		ListNodeInsert(&Vox_QueuedInterrupts, node);
#else
		Vox_QueuedInterrupts.ListNodeInsert(node);
#endif
		return;
	}
	if (type == 1) {
#ifdef RA2_MODERN_BUILD
		ListNodeInsert(&Vox_SpeechQueuesByPriority[priority], node);
#else
		Vox_SpeechQueuesByPriority[priority].ListNodeInsert(node);
#endif
		return;
	}
	if (priority == 3) {
#ifdef RA2_MODERN_BUILD
		ListNodeInsert(&Vox_CriticalSpeechQueue, node);
#else
		Vox_CriticalSpeechQueue.ListNodeInsert(node);
#endif
		return;
	}
#ifdef RA2_MODERN_BUILD
	if (Vox_QueuedInterrupts.prev == &Vox_QueuedInterrupts && Vox_CriticalSpeechQueue.prev == &Vox_CriticalSpeechQueue) {
#else
	if (Vox_QueuedInterrupts.Prev == &Vox_QueuedInterrupts && Vox_CriticalSpeechQueue.Prev == &Vox_CriticalSpeechQueue) {
#endif
		if (!Vox_PendingSpeech || Vox_PendingSpeech->Priority < priority) {
#ifdef RA2_MODERN_BUILD
			if (Vox_PendingSpeech) {
				Release_Vox_Node(Vox_PendingSpeech, true);
			}
			vox->State = 1;
#endif
			Vox_PendingSpeech = node;
			return;
		}
	}
	vox->State = 2;
	delete node;
}

// FUNCTION: GAMEMD 0x00752680
VoxNode * __fastcall Speech_Find(VoxClass * vox)
{
	VoxNode * node;
#ifdef RA2_MODERN_BUILD
	for (node = (VoxNode *)ListFirstItem(&Vox_CriticalSpeechQueue); node; node = (VoxNode *)ListNextItem(node)) {
#else
	for (node = (VoxNode *)Vox_CriticalSpeechQueue.ListFirstItem(); node; node = (VoxNode *)node->ListNextItem()) {
#endif
		if (node->Vox == vox) {
			return node;
		}
	}
	if (Vox_PendingSpeech && Vox_PendingSpeech->Vox == vox) {
		return Vox_PendingSpeech;
	}
	for (int i = 3; i >= 0; i--) {
#ifdef RA2_MODERN_BUILD
		for (node = (VoxNode *)ListFirstItem(&Vox_SpeechQueuesByPriority[i]); node; node = (VoxNode *)ListNextItem(node)) {
#else
		for (node = (VoxNode *)Vox_SpeechQueuesByPriority[i].ListFirstItem(); node; node = (VoxNode *)node->ListNextItem()) {
#endif
			if (node->Vox == vox) {
				return node;
			}
		}
	}
#ifdef RA2_MODERN_BUILD
	for (node = (VoxNode *)ListFirstItem(&Vox_QueuedInterrupts); node; node = (VoxNode *)ListNextItem(node)) {
#else
	for (node = (VoxNode *)Vox_QueuedInterrupts.ListFirstItem(); node; node = (VoxNode *)node->ListNextItem()) {
#endif
		if (node->Vox == vox) {
			return node;
		}
	}
	return NULL;
}

static int FindVox(char const * name)
{
	for (int i = 0; i < VoxArray.Count(); i++) {
		if (strcmpi(name, (char const *)VoxArray[i]) == 0) {
			return i;
		}
	}
	return -1;
}

// FUNCTION: GAMEMD 0x00752700
void VoxClass::Play(char const * name, int a, int b)
{
	if (name) {
		PlayIndex(FindVox(name), a, b);
	}
}

// FUNCTION: GAMEMD 0x00752760
void Speak_AI(void)
{
#ifdef RA2_MODERN_BUILD
	if (Debug_Quiet || !Audio_Device_Available() || !Vox_SpeechStreamer ||
		AudioStreamerIsLocked(Vox_SpeechStreamer) || AudioStreamerIsPlaying(Vox_SpeechStreamer)) {
#else
	if (Init_DebugQuietByte || !Audio_Device_Available() || !Vox_SpeechStreamer || AudioStreamerIsPlaying(Vox_SpeechStreamer)) {
#endif
		return;
	}
	if (AudioGetTime() <= Vox_SpeechRepeatDelay + AudioStreamerEndTimeStamp(Vox_SpeechStreamer) || Vox_SpeechSuspendCount) {
		return;
	}
	if (Vox_CurrentSpeech) {
		Vox_CurrentSpeech->State = 2;
		Vox_CurrentSpeech = NULL;
	}
	int type = 0;
	int priority = 0;
#ifdef RA2_MODERN_BUILD
	VoxNode * node = (VoxNode *)ListFirstItem(&Vox_QueuedInterrupts);
#else
	VoxNode * node = (VoxNode *)Vox_QueuedInterrupts.ListFirstItem();
#endif
	if (node) {
#ifdef RA2_MODERN_BUILD
		ListNodeRemove(node);
#else
		node->ListNodeRemove();
#endif
		if (Vox_PendingSpeech) {
#ifdef RA2_MODERN_BUILD
			Release_Vox_Node(Vox_PendingSpeech, true);
#else
			delete Vox_PendingSpeech;
#endif
			Vox_PendingSpeech = NULL;
		}
	} else {
#ifdef RA2_MODERN_BUILD
		node = (VoxNode *)ListFirstItem(&Vox_CriticalSpeechQueue);
#else
		node = (VoxNode *)Vox_CriticalSpeechQueue.ListFirstItem();
#endif
		if (node) {
#ifdef RA2_MODERN_BUILD
			ListNodeRemove(node);
#else
			node->ListNodeRemove();
#endif
			if (Vox_PendingSpeech) {
#ifdef RA2_MODERN_BUILD
				Release_Vox_Node(Vox_PendingSpeech, true);
#else
				delete Vox_PendingSpeech;
#endif
				Vox_PendingSpeech = NULL;
			}
		} else if (Vox_PendingSpeech) {
			node = Vox_PendingSpeech;
			Vox_PendingSpeech = NULL;
		} else {
			for (int i = 3; i >= 0; --i) {
#ifdef RA2_MODERN_BUILD
				node = (VoxNode *)ListFirstItem(&Vox_SpeechQueuesByPriority[i]);
#else
				node = (VoxNode *)Vox_SpeechQueuesByPriority[i].ListFirstItem();
#endif
				if (node) {
#ifdef RA2_MODERN_BUILD
					ListNodeRemove(node);
#else
					node->ListNodeRemove();
#endif
					break;
				}
			}
		}
	}
	VoxClass * vox = NULL;
	if (node) {
		vox = Release_Vox_Node(node, false, &type, &priority);
	}
	if (vox) {
		vox->State = 2;
		char name[256];
		strcpy(name, vox->GetFilename());
		strcat(name, ".WAV");
		if (AudioStreamerPlayWAV(Vox_SpeechStreamer, name, 1)) {
			Vox_SpeechRepeatDelay = 500;
			Vox_CurrentSpeech = vox;
			Vox_CurrentSpeechType = type;
			Vox_CurrentSpeechPriority = priority;
			vox->State = 0;
		}
	}
}

// FUNCTION: GAMEMD 0x007529A0
void __fastcall Speech_Stop(bool clear)
{
	if (Vox_CurrentSpeech) {
		Vox_CurrentSpeech->State = 2;
		Vox_CurrentSpeech = NULL;
	}
	if (Vox_SpeechStreamer) {
		AudioStreamerStop(Vox_SpeechStreamer);
	}
	if (clear) {
		Flush_Speech();
	}
}

// FUNCTION: GAMEMD 0x007529E0
int IsSpeechPlayingOrQueued(void)
{
	Speak_AI();
	if (Vox_SpeechStreamer) {
		if (AudioStreamerIsPlaying(Vox_SpeechStreamer)) {
			goto busy;
		}
#ifdef RA2_MODERN_BUILD
		if (Vox_QueuedInterrupts.prev != &Vox_QueuedInterrupts || Vox_CriticalSpeechQueue.prev != &Vox_CriticalSpeechQueue || Vox_PendingSpeech) {
#else
		if (Vox_QueuedInterrupts.Prev != &Vox_QueuedInterrupts || Vox_CriticalSpeechQueue.Prev != &Vox_CriticalSpeechQueue || Vox_PendingSpeech) {
#endif
			goto busy;
		}
		for (int i = 0; i < 4; i++) {
#ifdef RA2_MODERN_BUILD
			if (Vox_SpeechQueuesByPriority[i].prev != &Vox_SpeechQueuesByPriority[i]) {
#else
			if (Vox_SpeechQueuesByPriority[i].Prev != &Vox_SpeechQueuesByPriority[i]) {
#endif
				goto busy;
			}
		}
	}
	return 0;
busy:
	return 1;
}

// FUNCTION: GAMEMD 0x00752A40
void VoxClass::SilenceIndex(int index)
{
	if (index >= 0 && index < VoxArray.Count()) {
		VoxNode * node;
		while ((node = Speech_Find(VoxArray[index])) != NULL) {
#ifdef RA2_MODERN_BUILD
			if (node->prev != node) {
				ListNodeRemove(node);
#else
			if (node->Prev != node) {
				node->ListNodeRemove();
#endif
			}
			if (node == Vox_PendingSpeech) {
				Vox_PendingSpeech = NULL;
			}
			Release_Vox_Node(node, true);
		}
	}
}

extern char Global_EmptyString[];
extern AudioStreamer * Vox_TauntStreamer;
extern int Vox_TauntHoldCount;
int SpeechVolume = 255;

// FUNCTION: GAMEMD 0x00752AB0
void __fastcall Set_Speech_Volume(int volume)
{
	SpeechVolume = volume;
	if (volume >= 255) {
		SpeechVolume = 255;
	}
}

// FUNCTION: GAMEMD 0x00752AD0
int Aux_Stream_Init(void)
{
	if (!Vox_TauntStreamer) {
		Vox_TauntStreamer = AudioStreamerCreate(AudioGetDevice(), 3000);
		if (!Vox_TauntStreamer) {
			return 0;
		}
	}
	AudioStreamerSetName(Vox_TauntStreamer, "Taunt Stream");
#ifdef RA2_MODERN_BUILD
	AudioStreamerSetAttribs(Vox_TauntStreamer, AudioVoiceAttribs);
	AudioStreamerSetFadeAttribs(Vox_TauntStreamer, AudioGroupAttribs2);
#else
	AudioStreamerSetAttribs(Vox_SpeechStreamer, AudioVoiceAttribs);
	AudioStreamerSetFadeAttribs(Vox_SpeechStreamer, AudioGroupAttribs2);
#endif
	Vox_TauntHoldCount = 0;
	return 1;
}

// FUNCTION: GAMEMD 0x00752B40
void Aux_Stream_Shutdown(void)
{
	if (Vox_TauntStreamer) {
		AudioStreamerStop(Vox_TauntStreamer);
		AudioStreamerDestroy(Vox_TauntStreamer);
		Vox_TauntStreamer = NULL;
	}
}

// FUNCTION: GAMEMD 0x00752B70
int __fastcall PlayTaunt(int taunt)
{
	if (Vox_TauntStreamer && !Vox_TauntHoldCount) {
		char number = taunt & 0xf;
		if (number >= 1 && number <= 8) {
			char buffer[20];
			switch ((taunt >> 4) & 0xf) {
			case 0:
				sprintf(buffer, "taunts\\tauam%02i.wav", number);
				break;
			case 1:
				sprintf(buffer, "taunts\\tauko%02i.wav", number);
				break;
			case 2:
				sprintf(buffer, "taunts\\taufr%02i.wav", number);
				break;
			case 3:
				sprintf(buffer, "taunts\\tauge%02i.wav", number);
				break;
			case 4:
				sprintf(buffer, "taunts\\taubr%02i.wav", number);
				break;
			case 5:
				sprintf(buffer, "taunts\\tauli%02i.wav", number);
				break;
			case 6:
				sprintf(buffer, "taunts\\tauir%02i.wav", number);
				break;
			case 7:
				sprintf(buffer, "taunts\\taucu%02i.wav", number);
				break;
			case 8:
				sprintf(buffer, "taunts\\tauru%02i.wav", number);
				break;
			case 9:
				sprintf(buffer, "taunts\\tauyu%02i.wav", number);
				break;
			default:
				return 0;
			}
			return AudioStreamerPlayWAV(Vox_TauntStreamer, buffer, 0);
		}
	}
	return 0;
}

// FUNCTION: GAMEMD 0x00752CA0
void StopTaunt(void)
{
	if (Vox_TauntStreamer) {
		AudioStreamerStop(Vox_TauntStreamer);
	}
}

// FUNCTION: GAMEMD 0x00752CB0
VoxClass::VoxClass(char const * name)
{
	Volume = 1.0f;
#ifdef RA2_MODERN_BUILD
	if (name != NULL) {
		strncpy(Name, name, sizeof(Name) - 1);
		Name[sizeof(Name) - 1] = '\0';
	} else {
		Name[0] = '\0';
	}
#else
	strcpy(Name, name);
#endif
	Files[0][0] = '\0';
	Files[1][0] = '\0';
	Files[2][0] = '\0';
	Priority = 1;
	Type = 0;
	State = 2;
	VoxArray.Add(this);
}

// FUNCTION: GAMEMD 0x00752D60
VoxClass::~VoxClass(void)
{
	VoxArray.Delete(this);
}

// FUNCTION: GAMEMD 0x00752DB0
bool VoxClass::LoadFromINI(INIClass & ini)
{
	char buffer[500];

	ini.Reset();
	Volume = 1.0f;
	if (ini.Is_Present(Name)) {
		Volume = ini.Get_Float(Name, "Volume", Volume);
		ini.Get_String(Name, "Type", Global_EmptyString, buffer, sizeof(buffer));
		if (strlen(buffer)) {
			if (!strcmpi(buffer, "QUEUE")) {
				Type = 1;
			} else if (!strcmpi(buffer, "STANDARD")) {
				Type = 0;
			} else if (!strcmpi(buffer, "INTERRUPT")) {
				Type = 2;
			} else if (!strcmpi(buffer, "QUEUED_INTERRUPT")) {
				Type = 3;
			}
		}
		ini.Get_String(Name, "Priority", Global_EmptyString, buffer, sizeof(buffer));
		if (strlen(buffer)) {
			if (!strcmpi(buffer, "LOW")) {
				Priority = 0;
			} else if (!strcmpi(buffer, "NORMAL")) {
				Priority = 1;
			} else if (!strcmpi(buffer, "IMPORTANT")) {
				Priority = 2;
			} else if (!strcmpi(buffer, "CRITICAL")) {
				Priority = 3;
			}
		}
		ini.Get_String(Name, "Yuri", Global_EmptyString, buffer, sizeof(buffer));
		strncpy(Files[0], buffer, 9);
		Files[0][8] = '\0';
		ini.Get_String(Name, "Russian", Global_EmptyString, buffer, sizeof(buffer));
		strncpy(Files[1], buffer, 9);
		Files[1][8] = '\0';
		ini.Get_String(Name, "Allied", Global_EmptyString, buffer, sizeof(buffer));
		strncpy(Files[2], buffer, 9);
		Files[2][8] = '\0';
		return true;
	}
	return false;
}

static int FindVoxChecked(char const * name)
{
	if (name == NULL) return -1;
	return FindVox(name);
}

// FUNCTION: GAMEMD 0x00753000
void __fastcall LoadVoxDialogList(INIClass & ini)
{
	char const * const SECTION = "DialogList";

	if (ini.Is_Present(SECTION)) {
		int count = ini.Entry_Count(SECTION);
		for (int i = 0; i < count; i++) {
			char name[200];
			if (ini.Get_String(SECTION, ini.Get_Entry(SECTION, i), Global_EmptyString, name, sizeof(name))) {
				VoxClass * vox;
				int index = FindVoxChecked(name);
				if (index == -1) {
					vox = new VoxClass(name);
				} else {
					vox = VoxArray[index];
				}
				vox->LoadFromINI(ini);
			}
		}
	}
}

// FUNCTION: GAMEMD 0x007531A0
void Speech_Free_All(void)
{
	if (Vox_CurrentSpeech) {
		Vox_CurrentSpeech->State = 2;
		Vox_CurrentSpeech = NULL;
	}
	if (Vox_SpeechStreamer) {
		AudioStreamerStop(Vox_SpeechStreamer);
	}
	Flush_Speech();
	while (VoxArray.Count() > 0) {
		VoxClass * vox = VoxArray[0];
		delete vox;
	}
}

// FUNCTION: GAMEMD 0x00753250
int __fastcall Vox_From_Name(char const * name)
{
	return FindVoxChecked(name);
}

// FUNCTION: GAMEMD 0x007532A0
bool __fastcall Is_Speech_Finished(int index)
{
	if (index >= 0 && index < VoxArray.Count()) {
		return VoxArray[index]->State == 2;
	}
	return true;
}

// FUNCTION: GAMEMD 0x007532D0
VoxClass * VoxClass_From_Name(char const * name)
{
	if (name == NULL) return(NULL);

	if (!strcmpi(name, "<none>")) return(NULL);

	for (VoxType vox = VOX_FIRST; vox < VoxArray.Count(); vox = VoxType(vox + 1)) {
		if (stricmp(name, (char const *)VoxArray[vox]) == 0) {
			return(VoxArray[vox]);
		}
	}

	return(NULL);
}

// FUNCTION: GAMEMD 0x00753330
char const * Vox_Name(VoxType vox)
{
#ifdef RA2_MODERN_BUILD
	if (vox >= VOX_FIRST && vox < VoxArray.Count()) {
#else
	if (vox != VOX_NONE && vox < VoxArray.Count()) {
#endif
		return((char const *)VoxArray[vox]);
	}
	return("<none>");
}

// FUNCTION: GAMEMD 0x00753350
int __fastcall GetVoxIndex(VoxClass * vox)
{
	return VoxArray.ID(vox);
}

// FUNCTION: GAMEMD 0x00753380
char const * VoxClass::GetFilename(void) const
{
	if (Vox_EVAIndex == 0) {
		return Files[2];
	}
	if (Vox_EVAIndex == 1) {
		return Files[1];
	}
	return Files[0];
}

// FUNCTION: GAMEMD 0x007533A0
bool Get_Speech_State(void)
{
	return true;
}

// FUNCTION: GAMEMD 0x007533B0
HRESULT __fastcall Speech_Save(IStream * stream)
{
	unsigned tag = 0x566f7853;
	HRESULT hr = stream->Write(&tag, 4, NULL);
	if (hr >= 0) {
		tag = 0x566f7845;
		hr = stream->Write(&tag, 4, NULL);
	}
	return hr;
}

// FUNCTION: GAMEMD 0x007533F0
HRESULT __fastcall Speech_Load(IStream * stream)
{
	unsigned tag;
	int buf[3];

	if (Vox_CurrentSpeech) {
		Vox_CurrentSpeech->State = 2;
		Vox_CurrentSpeech = NULL;
	}
	if (Vox_SpeechStreamer) {
		AudioStreamerStop(Vox_SpeechStreamer);
	}
	Flush_Speech();
	HRESULT hr = stream->Read(&tag, 4, NULL);
	if (hr >= 0 && tag == 0x566f7853) {
		hr = stream->Read(&tag, 4, NULL);
		while (hr >= 0) {
			if (tag == 0x566f7845) {
				break;
			}
			if (tag != 0x566f7849) {
				hr = E_FAIL;
				break;
			}
			hr = stream->Read(buf, 12, NULL);
			if (hr < 0) {
				break;
			}
			if (Vox_SpeechStreamer && buf[0] >= 0 && buf[0] < VoxArray.Count()) {
				Speech_Enqueue(VoxArray[buf[0]], buf[1], buf[2]);
			}
			hr = stream->Read(&tag, 4, NULL);
		}
	}
	return hr;
}

// FUNCTION: GAMEMD 0x007534E0
void Set_EVA_Index(int index = 0)
{
	if (index == -1) {
		Set_EVA_Index();
		return;
	}
	Vox_EVAIndex = index;
}

// FUNCTION: GAMEMD 0x00753500
void Aux_Stream_Pause(void)
{
	if (Vox_TauntStreamer) {
		AudioStreamerPause(Vox_TauntStreamer);
	}
}

// FUNCTION: GAMEMD 0x00753510
void Taunt_Resume(void)
{
	if (Vox_TauntStreamer) {
		AudioStreamerResume(Vox_TauntStreamer);
	}
}

// FUNCTION: GAMEMD 0x00753520
int Aux_Stream_Hold(void)
{
	if (Vox_TauntStreamer) {
		return ++Vox_TauntHoldCount;
	}
#ifdef RA2_MODERN_BUILD
	return 0;
#endif
}

// FUNCTION: GAMEMD 0x00753540
void Aux_Stream_Unblock(void)
{
	if (Vox_TauntStreamer) {
		Vox_TauntHoldCount--;
		if (Vox_TauntHoldCount < 0) {
			Vox_TauntHoldCount = 0;
		}
	}
}

// FUNCTION: GAMEMD 0x00753570
int Add_Speech_Hold(void)
{
	int count = Vox_SpeechHoldCount + 1;
	Vox_SpeechHoldCount = count;
	return count;
}

// FUNCTION: GAMEMD 0x00753580
void Remove_Speech_Hold(void)
{
	if (Vox_SpeechHoldCount != 0) {
		if (--Vox_SpeechHoldCount < 0) {
			Vox_SpeechHoldCount = 0;
		}
	}
}

// FUNCTION: GAMEMD 0x007535B0
int Theme_Suspend(void)
{
	if (Vox_SpeechStreamer) {
		AudioStreamerPause(Vox_SpeechStreamer);
	}
	int count = Vox_SpeechSuspendCount + 1;
	Vox_SpeechSuspendCount = count;
	return count;
}

// FUNCTION: GAMEMD 0x007535D0
void Speech_Reset(void)
{
	if (Vox_CurrentSpeech) {
		Vox_CurrentSpeech->State = 2;
		Vox_CurrentSpeech = NULL;
	}
	if (Vox_SpeechStreamer) {
		AudioStreamerStop(Vox_SpeechStreamer);
	}
	Flush_Speech();
	Vox_SpeechSuspendCount = 0;
	Vox_SpeechHoldCount = 0;
}

// FUNCTION: GAMEMD 0x00753620
void Theme_Resume(void)
{
	if (Vox_SpeechStreamer) {
		AudioStreamerResume(Vox_SpeechStreamer);
	}
	if (Vox_SpeechSuspendCount != 0) {
		if (--Vox_SpeechSuspendCount < 0) {
			Vox_SpeechSuspendCount = 0;
		}
	}
}

// TEMPLATE: GAMEMD 0x00753650
// ?Clear@?$DynamicVectorClass@PAVVoxClass@@@@UAEXXZ
// TEMPLATE: GAMEMD 0x00753680
// ?ID@?$DynamicVectorClass@PAVVoxClass@@@@UAEHPBQAVVoxClass@@@Z
// TEMPLATE: GAMEMD 0x007536A0
// ?GetItem@?$VectorClass@PAVVoxClass@@@@UBEPAVVoxClass@@H@Z
// TEMPLATE: GAMEMD 0x007536B0
// ??8?$VectorClass@PAVVoxClass@@@@UBE_NABV0@@Z
// TEMPLATE: GAMEMD 0x007536F0
// ?Resize@?$VectorClass@PAVVoxClass@@@@UAE_NHPBQAVVoxClass@@@Z
template class VectorClass<VoxClass *>;
template class DynamicVectorClass<VoxClass *>;

// TEMPLATE: GAMEMD 0x007537A0
// ?Clear@?$VectorClass@PAVVoxClass@@@@UAEXXZ
// TEMPLATE: GAMEMD 0x007537D0
// ?ID@?$VectorClass@PAVVoxClass@@@@UAEHABQAVVoxClass@@@Z
// TEMPLATE: GAMEMD 0x00753810
// ?ID@?$VectorClass@PAVVoxClass@@@@UAEHPBQAVVoxClass@@@Z
// TEMPLATE: GAMEMD 0x00753830
// ?Resize@?$DynamicVectorClass@PAVVoxClass@@@@UAE_NHPBQAVVoxClass@@@Z
// TEMPLATE: GAMEMD 0x007538E0
// ?ID@?$DynamicVectorClass@PAVVoxClass@@@@UAEHABQAVVoxClass@@@Z
// SYNTHETIC: GAMEMD 0x00753910
// ??_G?$VectorClass@PAVVoxClass@@@@UAEPAXI@Z
// SYNTHETIC: GAMEMD 0x00753960
// ??_G?$DynamicVectorClass@PAVVoxClass@@@@UAEPAXI@Z

int Vox_CurrentSpeechType;
#ifdef RA2_MODERN_BUILD
ListHead Vox_QueuedInterrupts;
#else
SoundLink Vox_QueuedInterrupts;
#endif
volatile int Vox_SpeechHoldCount;
int Vox_CurrentSpeechPriority;
#ifdef RA2_MODERN_BUILD
ListHead Vox_CriticalSpeechQueue;
#else
SoundLink Vox_CriticalSpeechQueue;
#endif
volatile int Vox_SpeechSuspendCount;
#ifdef RA2_MODERN_BUILD
ListHead Vox_SpeechQueuesByPriority[4];
#else
SoundLink Vox_SpeechQueuesByPriority[4];
#endif
int Vox_TauntHoldCount;
VoxNode * Vox_PendingSpeech;
int Vox_SpeechQueuesInitialized;
int Vox_NextSpeechId;
VoxClass * Vox_CurrentSpeech;
int Vox_EVAIndex;
AudioStreamer * Vox_SpeechStreamer;
unsigned __int64 Vox_SpeechRepeatDelay;
AudioStreamer * Vox_TauntStreamer;

// Unidentified zero-initialized storage bounded by the neighboring retail symbols.
static unsigned char StorageAfterSpeechHoldCount[4] = {0};
static unsigned char StorageAfterTauntHoldCount[4] = {0};
