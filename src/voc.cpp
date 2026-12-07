// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#include "always.h"
#ifdef RA2_MODERN_BUILD
#include "auddsnd.h"
#include "audmem.h"
#endif
#include "geometry.h"
#include "voc.h"
#include "audevent.h"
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
#include <objidl.h>
#include <math.h>
#include <string.h>
#include <stdio.h>

AudioEventClass * __fastcall Audio_Event_Type_Find(char const * name);
#ifdef RA2_MODERN_BUILD
struct SoundNode : ListNode
#else
struct SoundNode : SoundLink
#endif
{
	AudioController Controller;
	Coord Position;
	int Flag;
	volatile int Retired;

	void Pause(void);
	void Resume(void);
};

#ifdef RA2_MODERN_BUILD

extern ListHead Voc_StaticSoundListHead;
extern AudioMemoryPool * Voc_StaticSoundNodes;
#else
struct SoundPool
{
	void MemoryPoolDestroy(void);
	SoundNode * MemoryPoolGetItem(void);
	void __fastcall MemoryPoolReturnItem(SoundNode * node);
};

extern SoundLink Voc_StaticSoundListHead;
extern SoundPool * Voc_StaticSoundNodes;
#endif
extern int Audio_Static_Sound_Count;
extern int Audio_Static_Sound_Maximum;

float __fastcall Volume_At(Coord const & coord, int * panning, AudioEventClass * voc);
AudioEvent * __fastcall UpdatePositionalSound(Coord const & coord, AudioController * controller);
#ifndef RA2_MODERN_BUILD
SoundPool * __fastcall MemoryPoolCreate_Call(int a, int b);
#endif
int __fastcall Audio_Priority_From_Name(char const * name, int * priority);
int __fastcall Audio_Control_Apply_Keyword(int * control, char const * name);
int __fastcall Audio_Event_Apply_Keyword(int * type, char const * name);
void Audio_Stop_Events(void);
void __fastcall Audio_Stop_Events(void);

bool Voc_VoicesEnabled = true;
int Voc_DefaultPriority = 2;
float Voc_DefaultVolumePercent = 80.0f;
float Voc_DefaultMinVolumePercent = 20.0f;
int Voc_DefaultTypeFlags = 0x20;
int Voc_DefaultRange = 10;
int Voc_DefaultLimit = 5;
int Voc_DefaultSoundControls;
#ifdef RA2_MODERN_BUILD
ListHead Voc_StaticSoundListHead;
AudioMemoryPool * Voc_StaticSoundNodes;
#else
SoundLink Voc_StaticSoundListHead;
SoundPool * Voc_StaticSoundNodes;
#endif
int Audio_Static_Sound_Count;
int Audio_Static_Sound_Maximum;
extern const float Voc_PercentToVolume;

DynamicVectorClass<VocClass *> VocArray;

#include "_map.h"
#include "cell.h"
#include "map.h"

// SYNTHETIC: GAMEMD 0x007500F0 SYMBOL
// _$E55
// SYNTHETIC: GAMEMD 0x00750110 SYMBOL
// _$E2
// SYNTHETIC: GAMEMD 0x00750140 SYMBOL
// _$E5
// SYNTHETIC: GAMEMD 0x00750160 SYMBOL
// _$E8
// SYNTHETIC: GAMEMD 0x00750180 SYMBOL
// _$E11
// SYNTHETIC: GAMEMD 0x007501A0 SYMBOL
// _$E14
// SYNTHETIC: GAMEMD 0x007501C0 SYMBOL
// _$E17
// SYNTHETIC: GAMEMD 0x007501E0 SYMBOL
// _$E20
// SYNTHETIC: GAMEMD 0x00750220 SYMBOL
// _$E23
// SYNTHETIC: GAMEMD 0x00750250 SYMBOL
// _$E26
// SYNTHETIC: GAMEMD 0x00750280 SYMBOL
// _$E29
// SYNTHETIC: GAMEMD 0x007502B0 SYMBOL
// _$E32
// SYNTHETIC: GAMEMD 0x007502C0 SYMBOL
// _$E35
// SYNTHETIC: GAMEMD 0x007502E0 SYMBOL
// _$E38
// SYNTHETIC: GAMEMD 0x00750300 SYMBOL
// _$E69
// SYNTHETIC: GAMEMD 0x00750340 SYMBOL
// _$E67

// FUNCTION: GAMEMD 0x00750380
VocClass::VocClass(char const * name)
{
	Voc = NULL;
	VocArray.Add(this);
	Voc = Audio_Event_Type_Find(name);
}

// FUNCTION: GAMEMD 0x007503F0
VocClass::~VocClass(void)
{
	VocArray.Delete(this);
}

// FUNCTION: GAMEMD 0x00750440
bool VocClass::Read_INI(INIClass & ini)
{
	char buffer[2048];

	ini.Reset();
	if (Voc == NULL || !ini.Is_Present(Voc->Audio_Event_Type_Name())) {
		return false;
	}

	ini.Get_String(Name(), "Sounds", "", buffer, sizeof(buffer));
	char * token = strtok(buffer, " \t\n");
	while (token != NULL) {
		Voc->Audio_Event_Type_Add_Sample(token);
		token = strtok(NULL, " \t\n");
	}

	float volume = ini.Get_Float(Name(), "Volume", Voc_DefaultVolumePercent) * Voc_PercentToVolume;
	if (volume > 1.0) {
		volume = 1.0f;
	} else if (volume <= 0.0f) {
		volume = 0.0f;
	}
	Voc->Audio_Event_Type_Set_Volume((int)(volume * 16384.0f));

	Voc->Audio_Event_Type_Set_Percent(ini.Get_Int(Name(), "VShift", 0));

	float minVolume = ini.Get_Float(Name(), "MinVolume", Voc_DefaultMinVolumePercent) * Voc_PercentToVolume;
	if (minVolume > 1.0) {
		minVolume = 1.0f;
	} else if (minVolume <= 0.0f) {
		minVolume = 0.0f;
	}
	Voc->Audio_Event_Type_Set_Min_Volume(minVolume);

	ini.Get_String(Name(), "Priority", "NORMAL", buffer, sizeof(buffer));
	int priority = Voc_DefaultPriority;
	Audio_Priority_From_Name(buffer, &priority);
	Voc->Audio_Event_Type_Set_Priority(priority);

	Voc->Audio_Event_Type_Set_Intro(ini.Get_Int(Name(), "Attack", 0));
	Voc->Audio_Event_Type_Set_Outro(ini.Get_Int(Name(), "Decay", 0));

	ini.Get_String(Name(), "Control", "", buffer, sizeof(buffer));
	token = strtok(buffer, " \t\n");
	int control = Voc_DefaultSoundControls;
	if (token != NULL) {
		control = 0;
		while (token != NULL) {
			Audio_Control_Apply_Keyword(&control, token);
			token = strtok(NULL, " \t\n");
		}
	}
	Voc->Audio_Event_Type_Set_Flags(control);

	ini.Get_String(Name(), "Type", "", buffer, sizeof(buffer));
	token = strtok(buffer, " \t\n");
	int type = Voc_DefaultTypeFlags;
	if (token != NULL) {
		type = 0x20;
		while (token != NULL) {
			Audio_Event_Apply_Keyword(&type, token);
			token = strtok(NULL, " \t\n");
		}
	}
	Voc->Audio_Event_Type_Set_Type(type);

	Voc->Audio_Event_Type_Set_Limit(ini.Get_Int(Name(), "Limit", Voc_DefaultLimit));
	Voc->Audio_Event_Type_Set_Loop(ini.Get_Int(Name(), "Loop", 0));
	Voc->Audio_Event_Type_Set_Range(ini.Get_Int(Name(), "Range", Voc_DefaultRange));

	ini.Get_String(Name(), "Delay", "", buffer, sizeof(buffer));
	token = strtok(buffer, " \t\n");
	int minDelay = 0;
	if (token != NULL) {
		minDelay = atoi(token);
		token = strtok(NULL, " \t\n");
	}
	int maxDelay = minDelay;
	if (token != NULL) {
		maxDelay = atoi(token);
	}
	Voc->Audio_Event_Type_Set_Delay(minDelay, maxDelay);

	ini.Get_String(Name(), "FShift", "", buffer, sizeof(buffer));
	token = strtok(buffer, " \t\n");
	int minShift = 0;
	if (token != NULL) {
		minShift = atoi(token);
		token = strtok(NULL, " \t\n");
	}
	int maxShift = minShift;
	if (token != NULL) {
		maxShift = atoi(token);
	}
	Voc->Audio_Event_Type_Set_FShift(minShift, maxShift);

	return true;
}

// FUNCTION: GAMEMD 0x00750920
void * VocClass::PlayGlobal(int voc, float volume, int panning, AudioController * controller)
{
	if (!Voc_VoicesEnabled) {
		return NULL;
	}

	AudioEventClass * type = NULL;
	if (voc >= 0 && voc < VocArray.Count()) {
		type = VocArray[voc]->Voc;
	}

	AudioEvent * event = NULL;
#ifdef RA2_MODERN_BUILD
	AudioServiceGuard guard;
#endif
	if (controller != NULL) {
		event = controller->GetEvent();
		if (event != NULL && AudioController::GetTypeForEvent(event) != type) {
#ifdef RA2_MODERN_BUILD
			AudioEventKill(event);
#else
			event->AudioEventKill();
#endif
			event = NULL;
		}
	}

	if (type != NULL) {
#ifdef RA2_MODERN_BUILD
		unsigned level = volume <= 0.0f ? 0u : (volume >= 1.0f ? 0x4000u : static_cast<unsigned>(volume * 16384.0f));
#else
		unsigned level = (unsigned)(volume * 16384.0f);
		if (level >= 0x4000) {
			level = 0x4000;
		}
#endif
		if (event == NULL) {
#ifdef RA2_MODERN_BUILD
			event = AudioEventCreate(type);
#else
			event = type->AudioEventCreate();
#endif
		}
		if (event != NULL) {
			AudioController::AdjustAudioEventVolume(event, level);
			AudioController::AdjustAudioEventPanning(event, panning);
		}
	}

	if (controller != NULL) {
		controller->SetEvent(event, type);
	}
	return event;
}

// FUNCTION: GAMEMD 0x007509E0
void * VocClass::PlayAt(int voc, Coord const & coord, AudioController * controller)
{
	if (!Voc_VoicesEnabled) {
		return NULL;
	}

	AudioEvent * event = NULL;
	AudioEventClass * type = NULL;
	if (voc >= 0 && voc < VocArray.Count()) {
		type = VocArray[voc]->Voc;
	}

#ifdef RA2_MODERN_BUILD
	int panning = 0;
	float volume = 0.0f;
	if (type != NULL) {
		volume = Volume_At(coord, &panning, type);
	}
	AudioServiceGuard guard;
	if (controller != NULL) {
		event = controller->GetEvent();
		if (event != NULL && AudioController::GetTypeForEvent(event) != type) {
			AudioEventKill(event);
			event = NULL;
		}
	}
	if (type != NULL) {
		if (volume > 0.0f) {
			unsigned level = volume >= 1.0f ? 0x4000u : static_cast<unsigned>(volume * 16384.0f);
			if (event == NULL) {
				event = AudioEventCreate(type);
			}
			if (event != NULL) {
				AudioController::AdjustAudioEventVolume(event, level);
				AudioController::AdjustAudioEventPanning(event, panning);
			}
		} else if (event != NULL) {
			AudioEventKill(event);
			event = NULL;
		}
	}
	if (controller != NULL) {
		controller->SetEvent(event, type);
	}
	return event;
#else
	if (controller != NULL) {
		event = controller->GetEvent();
		if (event != NULL && AudioController::GetTypeForEvent(event) != type) {
#ifdef RA2_MODERN_BUILD
			AudioEventKill(event);
#else
			event->AudioEventKill();
#endif
			event = NULL;
		}
	}

	if (type != NULL) {
		int panning;
		float volume = Volume_At(coord, &panning, type);
		if (volume > 0.0f) {
			unsigned level = (unsigned)(volume * 16384.0f);
			if (level >= 0x4000) {
				level = 0x4000;
			}
			if (event == NULL) {
#ifdef RA2_MODERN_BUILD
				event = AudioEventCreate(type);
#else
				event = type->AudioEventCreate();
#endif
			}
			if (event != NULL) {
				AudioController::AdjustAudioEventVolume(event, level);
				AudioController::AdjustAudioEventPanning(event, panning);
			}
		} else if (event != NULL) {
#ifdef RA2_MODERN_BUILD
			AudioEventKill(event);
#else
			event->AudioEventKill();
#endif
			event = NULL;
		}
	}

	if (controller != NULL) {
		controller->SetEvent(event, type);
	}
	return event;
#endif
}

// FUNCTION: GAMEMD 0x00750AC0
float __fastcall Volume_At(Coord const & coord, int * panning, AudioEventClass * voc)
{
	*panning = 0;
	float volume = 0.0f;
	float halfWidth = TacticalRect.Width * 0.5f;
	float halfHeight = TacticalRect.Height * 0.5f;
	float width = halfWidth + halfWidth;
	float range = (float)(voc->Audio_Event_Type_Range() * 60);
	int type = voc->Audio_Event_Type_Flags();

	if (type & 0x800) {
		Cell cell = Cell(coord.X / 256, coord.Y / 256);
		if (cell == CELL_NONE) {
			return 0.0f;
		}
		CellClass & cellptr = Map[cell];
		if (!cellptr.IsMapped && !cellptr.IsVisible) {
			return 0.0f;
		}
	}

	Point2D point;
	TacticalMap->Coord_To_Pixel(coord, point);
	float offset = point.X - halfWidth;
	float x = abs((int)offset);
	float y = abs((int)(point.Y - halfHeight));
	if (!(type & 0x40)) {
		x -= halfWidth;
		y -= halfHeight;
		if (x < 0.0f) {
			x = 0.0f;
		}
		if (y < 0.0f) {
			y = 0.0f;
		}
	}
	y = y + y;

	if (x < range && y < range && range > 0.0f) {
		volume = (range - (x > y ? x : y)) / range;
	}

	if (type & 0x10) {
		if (voc->Audio_Event_Type_Get_Rate() > volume) {
			volume = voc->Audio_Event_Type_Get_Rate();
		}
	}

	if (volume < 0.05) {
		return 0.0f;
	}

	if (offset < -width) {
		offset = -width;
	} else if (offset > width) {
		offset = width;
	}
	*panning = (int)(offset * 8192.0f / width + 8192.0f);
	return volume;
}

// FUNCTION: GAMEMD 0x00750D40
AudioEvent * __fastcall UpdatePositionalSound(Coord const & coord, AudioController * controller)
{
	AudioEvent * event = NULL;
	if (controller != NULL) {
#ifdef RA2_MODERN_BUILD
		AudioEventClass * type = controller->GetEventType();
		int panning = 0;
		float volume = 0.0f;
		if (type != NULL) {
			volume = Volume_At(coord, &panning, type);
		}
		AudioServiceGuard guard;
		event = controller->GetEvent();
		type = controller->GetEventType();
		if (type != NULL) {
			if (volume > 0.0f) {
				if (event == NULL && type->Audio_Event_Type_Loops_Forever() && Voc_VoicesEnabled) {
					event = AudioEventCreate(type);
					if (event != NULL) {
						event->Audio_Event_Set_Flag_8();
					}
				}
				if (event != NULL) {
					unsigned level = volume >= 1.0f ? 0x4000u : static_cast<unsigned>(volume * 16384.0f);
					AudioController::AdjustAudioEventVolume(event, level);
					AudioController::AdjustAudioEventPanning(event, panning);
				}
			} else if (event != NULL) {
				AudioEventKill(event);
				event = NULL;
			}
		}
		controller->SetEvent(event, type);
#else
		event = controller->GetEvent();
		AudioEventClass * type = controller->GetEventType();
		if (type != NULL) {
			int panning;
			float volume = Volume_At(coord, &panning, type);
			if (volume > 0.0f) {
				if (event == NULL && type->Audio_Event_Type_Loops_Forever() && Voc_VoicesEnabled) {
#ifdef RA2_MODERN_BUILD
					event = AudioEventCreate(type);
#else
					event = type->AudioEventCreate();
#endif
					if (event != NULL) {
						event->Audio_Event_Set_Flag_8();
					}
				}
				if (event != NULL) {
					unsigned level = (unsigned)(volume * 16384.0f);
					if (level >= 0x4000) {
						level = 0x4000;
					}
					AudioController::AdjustAudioEventVolume(event, level);
					AudioController::AdjustAudioEventPanning(event, panning);
				}
			} else if (event != NULL) {
#ifdef RA2_MODERN_BUILD
				AudioEventKill(event);
#else
				event->AudioEventKill();
#endif
				event = NULL;
			}
		}
		controller->SetEvent(event, type);
#endif
	}
	return event;
}

// FUNCTION: GAMEMD 0x00750E20
void * VocClass::PlayIndexAtPos(int voc, Coord const & coord, int flag)
{
	if (voc < 0) {
		return NULL;
	}

#ifdef RA2_MODERN_BUILD
	if (Voc_StaticSoundNodes == NULL) {
		return NULL;
	}
	SoundNode * node = static_cast<SoundNode *>(MemoryPoolGetItem(Voc_StaticSoundNodes));
#else
	SoundNode * node = Voc_StaticSoundNodes->MemoryPoolGetItem();
#endif
	if (node == NULL) {
		return NULL;
	}

	node->Controller.Init();
#ifdef RA2_MODERN_BUILD
	ListNodeInit(node);
#else
	node->ListNodeInit();
#endif
	node->Retired = 0;
	node->Position = coord;
	node->Flag = flag;
	void * event = PlayAt(voc, node->Position, &node->Controller);
#ifdef RA2_MODERN_BUILD
	ListNodeInsert(&Voc_StaticSoundListHead, node);
#else
	Voc_StaticSoundListHead.ListNodeInsert(node);
#endif
	Audio_Static_Sound_Count++;
	if (Audio_Static_Sound_Count > Audio_Static_Sound_Maximum) {
		Audio_Static_Sound_Maximum = Audio_Static_Sound_Count;
	}
	return event;
}

// FUNCTION: GAMEMD 0x00750EC0
void Sound_Service(void)
{
#ifdef RA2_MODERN_BUILD
	if (!Voc_StaticSoundListHead.next) {
		return;
	}
	SoundNode * node = (SoundNode *)ListFirstItem(&Voc_StaticSoundListHead);
#else
	SoundNode * node = (SoundNode *)Voc_StaticSoundListHead.ListFirstItem();
#endif
	while (node != NULL) {
#ifdef RA2_MODERN_BUILD
		SoundNode * next = (SoundNode *)ListNextItem(node);
#else
		SoundNode * next = (SoundNode *)node->ListNextItem();
#endif
		if (node->Retired == 0) {
			UpdatePositionalSound(node->Position, &node->Controller);
		}
		if (node->Controller.GetEvent() == NULL) {
			AudioEventClass * type = node->Controller.GetEventType();
			if (type == NULL || !type->Audio_Event_Type_Loops_Forever()) {
#ifdef RA2_MODERN_BUILD
				ListNodeRemove(node);
				if (Voc_StaticSoundNodes) {
					MemoryPoolReturnItem(Voc_StaticSoundNodes, node);
				}
#else
				node->ListNodeRemove();
				Voc_StaticSoundNodes->MemoryPoolReturnItem(node);
#endif
				Audio_Static_Sound_Count--;
			}
		}
		node = next;
	}
}

// FUNCTION: GAMEMD 0x00750F40
void __fastcall EndStaticSoundsAt(Coord const * coord, int mask)
{
#ifdef RA2_MODERN_BUILD
	if (!coord || !Voc_StaticSoundListHead.next) {
		return;
	}
	SoundNode * node = (SoundNode *)ListFirstItem(&Voc_StaticSoundListHead);
#else
	SoundNode * node = (SoundNode *)Voc_StaticSoundListHead.ListFirstItem();
#endif
	while (node != NULL) {
		if ((node->Flag & mask) && node->Position == *coord) {
			node->Controller.End();
		}
#ifdef RA2_MODERN_BUILD
		node = (SoundNode *)ListNextItem(node);
#else
		node = (SoundNode *)node->ListNextItem();
#endif
	}
}

// FUNCTION: GAMEMD 0x00750FA0
void Sound_Clear_Static(void)
{
#ifdef RA2_MODERN_BUILD
	if (!Voc_StaticSoundListHead.next) {
		return;
	}
	SoundNode * node = (SoundNode *)ListFirstItem(&Voc_StaticSoundListHead);
#else
	SoundNode * node = (SoundNode *)Voc_StaticSoundListHead.ListFirstItem();
#endif
	while (node != NULL) {
#ifdef RA2_MODERN_BUILD
		SoundNode * next = (SoundNode *)ListNextItem(node);
#else
		SoundNode * next = (SoundNode *)node->ListNextItem();
#endif
		node->Controller.Stop();
#ifdef RA2_MODERN_BUILD
		ListNodeRemove(node);
		if (Voc_StaticSoundNodes) {
			MemoryPoolReturnItem(Voc_StaticSoundNodes, node);
		}
#else
		node->ListNodeRemove();
		Voc_StaticSoundNodes->MemoryPoolReturnItem(node);
#endif
		Audio_Static_Sound_Count--;
		node = next;
	}
}

// FUNCTION: GAMEMD 0x00750FF0
void SoundNode::Pause(void)
{
	Retired++;
	AudioEvent * event = Controller.GetEvent();
	if (event == NULL) {
		return;
	}
	event->Audio_Event_Pause();
}

// FUNCTION: GAMEMD 0x00751010
void SoundNode::Resume(void)
{
	if (Retired != 0) {
		if (--Retired < 0) {
			Retired = 0;
		}
		AudioEvent * event = Controller.GetEvent();
		if (event != NULL) {
			event->Audio_Event_Resume();
		}
	}
}

// FUNCTION: GAMEMD 0x00751040
void Sound_Pause_All(void)
{
#ifdef RA2_MODERN_BUILD
	if (!Voc_StaticSoundListHead.next) {
		return;
	}
	SoundNode * node = (SoundNode *)ListFirstItem(&Voc_StaticSoundListHead);
#else
	SoundNode * node = (SoundNode *)Voc_StaticSoundListHead.ListFirstItem();
#endif
	while (node != NULL) {
		node->Retired++;
		AudioEvent * event = node->Controller.GetEvent();
		if (event != NULL) {
			event->Audio_Event_Pause();
		}
#ifdef RA2_MODERN_BUILD
		node = (SoundNode *)ListNextItem(node);
#else
		node = (SoundNode *)node->ListNextItem();
#endif
	}
}

// FUNCTION: GAMEMD 0x00751080
void Sound_Resume_All(void)
{
#ifdef RA2_MODERN_BUILD
	if (!Voc_StaticSoundListHead.next) {
		return;
	}
	SoundNode * node = (SoundNode *)ListFirstItem(&Voc_StaticSoundListHead);
#else
	SoundNode * node = (SoundNode *)Voc_StaticSoundListHead.ListFirstItem();
#endif
	while (node != NULL) {
		node->Resume();
#ifdef RA2_MODERN_BUILD
		node = (SoundNode *)ListNextItem(node);
#else
		node = (SoundNode *)node->ListNextItem();
#endif
	}
}

// FUNCTION: GAMEMD 0x007510D0
void LoadVocDefinitions(INIClass & ini)
{
	char buffer[2048];
	char name[32];

#ifdef RA2_MODERN_BUILD
	if (Voc_StaticSoundNodes != NULL) {
		Sound_Clear_Static();
		MemoryPoolDestroy(Voc_StaticSoundNodes);
		Voc_StaticSoundNodes = NULL;
	}
	ListInit(&Voc_StaticSoundListHead);
	Voc_StaticSoundNodes = MemoryPoolCreate(200, sizeof(SoundNode));
#else
	Voc_StaticSoundListHead.ListInit();
	Voc_StaticSoundNodes = MemoryPoolCreate_Call(200, 60);
#endif
	Audio_Static_Sound_Count = 0;
	Audio_Static_Sound_Maximum = 0;

	if (ini.Is_Present("Defaults")) {
		Voc_DefaultVolumePercent = (float)ini.Get_Float("Defaults", "Volume", Voc_DefaultVolumePercent);
		Voc_DefaultMinVolumePercent = (float)ini.Get_Float("Defaults", "MinVolume", Voc_DefaultMinVolumePercent);

		ini.Get_String("Defaults", "Priority", "NORMAL", buffer, sizeof(buffer));
		Audio_Priority_From_Name(buffer, &Voc_DefaultPriority);

		ini.Get_String("Defaults", "Control", "", buffer, sizeof(buffer));
		char * token = strtok(buffer, " \t\n");
		if (token != NULL) {
			Voc_DefaultSoundControls = 0;
			while (token != NULL) {
				Audio_Control_Apply_Keyword(&Voc_DefaultSoundControls, token);
				token = strtok(NULL, " \t\n");
			}
		}

		ini.Get_String("Defaults", "Type", "", buffer, sizeof(buffer));
		token = strtok(buffer, " \t\n");
		if (token != NULL) {
			Voc_DefaultTypeFlags = 0x20;
			while (token != NULL) {
				Audio_Event_Apply_Keyword(&Voc_DefaultTypeFlags, token);
				token = strtok(NULL, " \t\n");
			}
		}

		Voc_DefaultLimit = ini.Get_Int("Defaults", "Limit", Voc_DefaultLimit);
		Voc_DefaultRange = ini.Get_Int("Defaults", "Range", Voc_DefaultRange);
	}

	if (ini.Is_Present("SoundList")) {
		int count = ini.Entry_Count("SoundList");
		for (int i = 0; i < count; i++) {
			if (ini.Get_String("SoundList", ini.Get_Entry("SoundList", i), "", name, sizeof(name))) {
				int index = VocClass::FindIndex(name);
				VocClass * entry;
				if (index == -1) {
					entry = new VocClass(name);
				} else {
					entry = VocArray[index];
				}
				entry->Read_INI(ini);
			}
		}
	}
}

// FUNCTION: GAMEMD 0x007513F0
void Free_Vocs(void)
{
	while (VocArray.Count() > 0) {
		VocClass * entry = VocArray[0];
		if (entry != NULL) {
			delete entry;
		}
	}

	if (Voc_StaticSoundNodes != NULL) {
		Sound_Clear_Static();
#ifdef RA2_MODERN_BUILD
		MemoryPoolDestroy(Voc_StaticSoundNodes);
#else
		Voc_StaticSoundNodes->MemoryPoolDestroy();
#endif
		Voc_StaticSoundNodes = NULL;
	}
}

// FUNCTION: GAMEMD 0x007514D0
// VocClass::FindIndex
int __fastcall VocClass::FindIndex(char const * name)
{
	if (name != NULL) {
		for (int i = 0; i < VocArray.Count(); i++) {
			if (stricmp(name, VocArray[i]->Name()) == 0) {
				return i;
			}
		}
	}
	return -1;
}

// FUNCTION: GAMEMD 0x00751520
VocClass * __fastcall VocClass_From_Name(char const * name)
{
	if (name != NULL && stricmp(name, "<none>") != 0) {
		for (int i = 0; i < VocArray.Count(); i++) {
			if (stricmp(name, VocArray[i]->Name()) == 0) {
				return VocArray[i];
			}
		}
	}
	return NULL;
}

// FUNCTION: GAMEMD 0x00751590
char const * __fastcall Voc_Name(int index)
{
	if (index < 0 || index >= VocArray.Count()) {
		return "<none>";
	}
	AudioEventClass * voc = VocArray[index]->Voc;
	if (voc != NULL) {
		return voc->Audio_Event_Type_Name();
	}
	return "Invalid Voc";
}

// FUNCTION: GAMEMD 0x007515C0
int __fastcall GetVocIndex(VocClass * entry)
{
	for (int i = 0; i < VocArray.Count(); i++) {
		if (VocArray[i] == entry) {
			return i;
		}
	}
	return -1;
}

// FUNCTION: GAMEMD 0x007515F0
bool __fastcall VocHasEventType(VocClass * entry)
{
	return entry->Voc != NULL;
}

// FUNCTION: GAMEMD 0x00751600
char const * VocClass::Name(void)
{
	return Voc != NULL ? Voc->Audio_Event_Type_Name() : "Invalid Voc";
}

// FUNCTION: GAMEMD 0x00751620
HRESULT __fastcall Voc_Static_Save(IStream * stream)
{
#ifdef RA2_MODERN_BUILD
	int count = Voc_StaticSoundListHead.next ? ListCountItems(&Voc_StaticSoundListHead) : 0;
#else
	int count = Voc_StaticSoundListHead.ListCountItems();
#endif
	HRESULT result = stream->Write(&count, sizeof(count), NULL);
	if (SUCCEEDED(result)) {
#ifdef RA2_MODERN_BUILD
		SoundNode * node = Voc_StaticSoundListHead.next ? (SoundNode *)ListFirstItem(&Voc_StaticSoundListHead) : NULL;
#else
		SoundNode * node = (SoundNode *)Voc_StaticSoundListHead.ListFirstItem();
#endif
		while (node) {
			struct VocStaticRecord {
				int Index;
				Coord Position;
			} entry;
			int index = -1;
			entry.Index = index;
			if (node->Controller.EventType) {
				char const * name = node->Controller.EventType->Audio_Event_Type_Name();
				if (name) index = VocClass::FindIndex(name);
				entry.Index = index;
			}
			entry.Position.X = node->Position.X;
			entry.Position.Y = node->Position.Y;
			entry.Position.Z = node->Position.Z;
			result = stream->Write(&entry, sizeof(entry), NULL);
			if (FAILED(result)) return result;
#ifdef RA2_MODERN_BUILD
			node = (SoundNode *)ListNextItem(node);
#else
			node = (SoundNode *)node->ListNextItem();
#endif
		}
	}
	return result;
}

// FUNCTION: GAMEMD 0x00751710
HRESULT __fastcall Static_Sounds_Load(IStream * stream)
{
	Sound_Clear_Static();
	Audio_Stop_Events();
	int count;
	HRESULT result = stream->Read(&count, sizeof(count), NULL);
	if (SUCCEEDED(result)) {
		for (int i = 0; i < count; i++) {
			struct VocStaticRecord {
				int Index;
				CoordStruct Position;
			} entry;
			result = stream->Read(&entry, sizeof(entry), NULL);
			if (FAILED(result)) break;
			if (entry.Index != -1 && entry.Index < VocArray.Count() && entry.Index >= 0) {
				VocClass * restored = VocArray[entry.Index];
				if (restored->Voc != NULL && restored->Voc->Audio_Event_Type_Loops_Forever()) {
					VocClass::PlayIndexAtPos(entry.Index, Coord(entry.Position), 0);
				}
			}
		}
	}
	return result;
}

// FUNCTION: GAMEMD 0x007518A0
void __fastcall Controller_Set_Voc(AudioController * controller, int voc)
{
	if (voc >= 0 && voc < VocArray.Count()) {
		controller->SetEvent(NULL, VocArray[voc]->Voc);
	}
}

// FUNCTION: GAMEMD 0x007518C0
void __fastcall SetVoicesEnabled(bool enabled)
{
	Voc_VoicesEnabled = enabled;
}

// TEMPLATE: GAMEMD 0x007518D0
// ?Clear@?$DynamicVectorClass@PAVVocClass@@@@UAEXXZ
// TEMPLATE: GAMEMD 0x00751900
// ?ID@?$DynamicVectorClass@PAVVocClass@@@@UAEHPBQAVVocClass@@@Z
// TEMPLATE: GAMEMD 0x00751920
// ?GetItem@?$VectorClass@PAVVocClass@@@@UBEPAVVocClass@@H@Z
template class DynamicVectorClass<VocClass *>;

// TEMPLATE: GAMEMD 0x00751930
// ??8?$VectorClass@PAVVocClass@@@@UBE_NABV0@@Z
// TEMPLATE: GAMEMD 0x00751970
// ?Resize@?$VectorClass@PAVVocClass@@@@UAE_NHPBQAVVocClass@@@Z
template class VectorClass<VocClass *>;

// TEMPLATE: GAMEMD 0x00751A20
// ?Clear@?$VectorClass@PAVVocClass@@@@UAEXXZ
// TEMPLATE: GAMEMD 0x00751A50
// ?ID@?$VectorClass@PAVVocClass@@@@UAEHABQAVVocClass@@@Z
// TEMPLATE: GAMEMD 0x00751A90
// ?ID@?$VectorClass@PAVVocClass@@@@UAEHPBQAVVocClass@@@Z
// TEMPLATE: GAMEMD 0x00751AB0
// ?Resize@?$DynamicVectorClass@PAVVocClass@@@@UAE_NHPBQAVVocClass@@@Z
// TEMPLATE: GAMEMD 0x00751B60
// ?ID@?$DynamicVectorClass@PAVVocClass@@@@UAEHABQAVVocClass@@@Z
// SYNTHETIC: GAMEMD 0x00751B90
// ??_G?$VectorClass@PAVVocClass@@@@UAEPAXI@Z
// SYNTHETIC: GAMEMD 0x00751BE0
// ??_G?$DynamicVectorClass@PAVVocClass@@@@UAEPAXI@Z
