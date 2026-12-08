// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#define INCLUDE_COM
#include "always.h"
#ifdef RA2_MODERN_BUILD
#include "tactical.h"
#include "revent.h"
#include "map.h"
#include "mt_async_sim.h"
#endif
#include "fastmath.h"
#include "wwmath.h"
#include "geometry.h"
#include "ion.h"
#ifdef RA2_MODERN_BUILD
#include "dsurface.h"
#endif
#include "_convert.h"
#include "_map.h"
#include "_mixfile.h"
#include "_rect.h"
#include "_rules.h"
#include "_surface.h"
#include "aircraft.h"
#include "anim.h"
#include "building.h"
#include "ccrand.h"
#include "cell.h"
#include "combat.h"
#include "convert.h"
#include "data.h"
#include "draw.h"
#include "foot.h"
#include "globals.h"
#include "gscreen.h"
#include "house.h"
#include "msglist.h"
#include "rules.h"
#include "scenario.h"
#include "session.h"
#include "stringtable.h"
#include "voc.h"
#include "vox.h"
#include "swizzle.h"
#include "vector.h"
#include "hashtable.h"
#include "scheme.h"
#include "capmgr.h"
#include "lightcon.h"
#include <objidl.h>
#include "msanim.h"
#include "cast.h"
#include "lightstorm.h"

// SYNTHETIC: GAMEMD 0x00539350 SYMBOL
// _$E2
// SYNTHETIC: GAMEMD 0x00539380 SYMBOL
// _$E5
// SYNTHETIC: GAMEMD 0x005393A0 SYMBOL
// _$E8
// SYNTHETIC: GAMEMD 0x005393C0 SYMBOL
// _$E11
// SYNTHETIC: GAMEMD 0x005393E0 SYMBOL
// _$E14
// SYNTHETIC: GAMEMD 0x00539400 SYMBOL
// _$E17
// SYNTHETIC: GAMEMD 0x00539420 SYMBOL
// _$E20
// SYNTHETIC: GAMEMD 0x00539460 SYMBOL
// _$E23
// SYNTHETIC: GAMEMD 0x00539490 SYMBOL
// _$E26
// SYNTHETIC: GAMEMD 0x005394C0 SYMBOL
// _$E29
// SYNTHETIC: GAMEMD 0x005394F0 SYMBOL
// _$E32
// SYNTHETIC: GAMEMD 0x00539500 SYMBOL
// _$E35
// SYNTHETIC: GAMEMD 0x00539520 SYMBOL
// _$E38
// SYNTHETIC: GAMEMD 0x00539540 SYMBOL
// _$E47

#ifdef RA2_MODERN_BUILD


extern DSurface * Ion_ChronoScreenEffect;
#else
extern Cell Ion_CellNone;

struct ScreenEffect {
	virtual ~ScreenEffect(void);
};

extern ScreenEffect * Ion_ChronoScreenEffect;
#endif
extern int Ion_ChronoFramesRemaining;
extern int Ion_ChronoEffectStage;
#ifndef RA2_MODERN_BUILD
void __fastcall RecalcLighting(int, int, int, bool);
#endif
void __fastcall UpdateLighting(void);
void __fastcall Fade_Out_Nuke_Flash(void);
void __fastcall Update_Psychic_Dominator(void);
void __fastcall Update_Chrono_Screen_Effect(void);
void __fastcall Apply_Lightning_Strike(Coord);
#ifndef RA2_MODERN_BUILD
int __fastcall Tactical_Pixel_To_Z_Lepton(int);
void __fastcall RadarEventClass_Create(int, Cell);
#endif
DynamicVectorClass<ColorScheme *> * __fastcall GetPaletteSchemesFromIterator(HashIterator * it);
int __fastcall SchemeLibrary_Count(void);
#ifdef RA2_MODERN_BUILD
namespace Unsorted { extern Cell CellSpreadTable[]; }
#else
extern int Ion_BridgeLeptonHeight;
extern int Ion_LevelLeptonHeight;
extern Coord Ion_CoordNone;
extern int Map_CellSpreadRadiusCounts[];
namespace Unsorted { extern Cell CellSpreadTable[]; extern int CurrentFrame; }
#endif

#include "ionblast.h"




#ifdef RA2_MODERN_BUILD
Cell LightningStorm::Coords = CELL_NONE;
Cell PsyDom::Coords = CELL_NONE;
#else
Cell LightningStorm::Coords = Ion_CellNone;
Cell PsyDom::Coords = Ion_CellNone;
#endif
DynamicVectorClass<AnimClass const *> LightningStorm::CloudsManifesting;

DynamicVectorClass<AnimClass const *> LightningStorm::CloudsPresent;
DynamicVectorClass<AnimClass const *> LightningStorm::BoltsPresent;

// SYNTHETIC: GAMEMD 0x00539560 SYMBOL
// _$E164
// SYNTHETIC: GAMEMD 0x00539570 SYMBOL
// _$E167
// SYNTHETIC: GAMEMD 0x00539580 SYMBOL
// _$E173
// SYNTHETIC: GAMEMD 0x005395C0 SYMBOL
// _$E170
// SYNTHETIC: GAMEMD 0x00539620 SYMBOL
// _$E179
// SYNTHETIC: GAMEMD 0x00539660 SYMBOL
// _$E176
// SYNTHETIC: GAMEMD 0x005396C0 SYMBOL
// _$E184
// SYNTHETIC: GAMEMD 0x00539700 SYMBOL
// _$E182

// FUNCTION: GAMEMD 0x00539760
void IonStormClass::Init(void)
{
#ifdef RA2_MODERN_BUILD
	PsyDom::Coords = CELL_NONE;
	LightningStorm::Coords = CELL_NONE;
#else
	PsyDom::Coords = Ion_CellNone;
	LightningStorm::Coords = Ion_CellNone;
#endif
	LightningStorm::Active = false;
	NukeFlash::Status = 0;
	LightningStorm::StartTime = -1;
	LightningStorm::Duration = -1;
	NukeFlash::StartTime = -1;
	NukeFlash::Duration = -1;
	PsyDom::Status = 0;
	PsyDom::Anim = NULL;
	PsyDom::Owner = NULL;
	LightningStorm::Deferment = 0;
	LightningStorm::Owner = NULL;
	LightningStorm::CloudsManifesting.Clear();
	LightningStorm::CloudsPresent.Clear();
	LightningStorm::BoltsPresent.Clear();
	Scen->DesiredAmbientLight = Scen->AmbientLight;
	if (Ion_ChronoScreenEffect != NULL) {
		delete Ion_ChronoScreenEffect;
	}
	Ion_ChronoFramesRemaining = 0;
	Ion_ChronoScreenEffect = NULL;
	Ion_ChronoEffectStage = 0;
	RecalcLighting(-1, -1, -1, 0);
}

// FUNCTION: GAMEMD 0x00539890
HRESULT IonStormClass::Save(IStream * stream)
{
	int count;
	AnimClass const * item;
	HRESULT hr = stream->Write(&LightningStorm::Active, sizeof(LightningStorm::Active), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Write(&LightningStorm::StartTime, sizeof(LightningStorm::StartTime), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Write(&LightningStorm::Duration, sizeof(LightningStorm::Duration), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Write(&LightningStorm::Deferment, sizeof(LightningStorm::Deferment), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Write(&LightningStorm::TimeToEnd, sizeof(LightningStorm::TimeToEnd), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Write(&NukeFlash::StartTime, sizeof(NukeFlash::StartTime), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Write(&NukeFlash::Duration, sizeof(NukeFlash::Duration), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Write(&NukeFlash::Status, sizeof(NukeFlash::Status), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Write(&PsyDom::Status, sizeof(PsyDom::Status), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Write(&PsyDom::Anim, sizeof(PsyDom::Anim), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Write(&LightningStorm::Coords, sizeof(LightningStorm::Coords), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Write(&PsyDom::Coords, sizeof(PsyDom::Coords), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Write(&LightningStorm::Owner, sizeof(LightningStorm::Owner), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Write(&PsyDom::Owner, sizeof(PsyDom::Owner), NULL);
	if (FAILED(hr)) return(hr);

	count = LightningStorm::CloudsManifesting.Count();
	hr = stream->Write(&count, sizeof(count), NULL);
	if (FAILED(hr)) return(hr);
	for (int i1 = 0; i1 < count; i1++) {
		item = LightningStorm::CloudsManifesting[i1];
		hr = stream->Write(&item, sizeof(item), NULL);
		if (FAILED(hr)) return(hr);
	}

	count = LightningStorm::CloudsPresent.Count();
	hr = stream->Write(&count, sizeof(count), NULL);
	if (FAILED(hr)) return(hr);
	for (int i2 = 0; i2 < count; i2++) {
		item = LightningStorm::CloudsPresent[i2];
		hr = stream->Write(&item, sizeof(item), NULL);
		if (FAILED(hr)) return(hr);
	}

	count = LightningStorm::BoltsPresent.Count();
	hr = stream->Write(&count, sizeof(count), NULL);
	if (FAILED(hr)) return(hr);
	for (int i3 = 0; i3 < count; i3++) {
		item = LightningStorm::BoltsPresent[i3];
		hr = stream->Write(&item, sizeof(item), NULL);
		if (FAILED(hr)) return(hr);
	}
	return(hr);
}

// FUNCTION: GAMEMD 0x00539AE0
HRESULT IonStormClass::Load(IStream * stream)
{
	int count;
	AnimClass const * item;
	HRESULT hr = stream->Read(&LightningStorm::Active, sizeof(LightningStorm::Active), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Read(&LightningStorm::StartTime, sizeof(LightningStorm::StartTime), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Read(&LightningStorm::Duration, sizeof(LightningStorm::Duration), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Read(&LightningStorm::Deferment, sizeof(LightningStorm::Deferment), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Read(&LightningStorm::TimeToEnd, sizeof(LightningStorm::TimeToEnd), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Read(&NukeFlash::StartTime, sizeof(NukeFlash::StartTime), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Read(&NukeFlash::Duration, sizeof(NukeFlash::Duration), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Read(&NukeFlash::Status, sizeof(NukeFlash::Status), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Read(&PsyDom::Status, sizeof(PsyDom::Status), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Read(&PsyDom::Anim, sizeof(PsyDom::Anim), NULL);
	if (FAILED(hr)) return(hr);

	Swizzle_Pointer(&PsyDom::Anim);

	hr = stream->Read(&LightningStorm::Coords, sizeof(LightningStorm::Coords), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Read(&PsyDom::Coords, sizeof(PsyDom::Coords), NULL);
	if (FAILED(hr)) return(hr);

	hr = stream->Read(&LightningStorm::Owner, sizeof(LightningStorm::Owner), NULL);
	if (FAILED(hr)) return(hr);

	Swizzle_Pointer(&LightningStorm::Owner);

	hr = stream->Read(&PsyDom::Owner, sizeof(PsyDom::Owner), NULL);
	if (FAILED(hr)) return(hr);

	Swizzle_Pointer(&PsyDom::Owner);

	hr = stream->Read(&count, sizeof(count), NULL);
	if (FAILED(hr)) return(hr);
	for (int i1 = 0; i1 < count; i1++) {
		hr = stream->Read(&item, sizeof(item), NULL);
		if (FAILED(hr)) return(hr);
		LightningStorm::CloudsManifesting.Add(item);
	}
	for (int j1 = 0; j1 < count; j1++) {
		Swizzle_Pointer(&LightningStorm::CloudsManifesting[j1]);
	}

	hr = stream->Read(&count, sizeof(count), NULL);
	if (FAILED(hr)) return(hr);
	for (int i2 = 0; i2 < count; i2++) {
		hr = stream->Read(&item, sizeof(item), NULL);
		if (FAILED(hr)) return(hr);
		LightningStorm::CloudsPresent.Add(item);
	}
	for (int j2 = 0; j2 < count; j2++) {
		Swizzle_Pointer(&LightningStorm::CloudsPresent[j2]);
	}

	hr = stream->Read(&count, sizeof(count), NULL);
	if (FAILED(hr)) return(hr);
	for (int i3 = 0; i3 < count; i3++) {
		hr = stream->Read(&item, sizeof(item), NULL);
		if (FAILED(hr)) return(hr);
		LightningStorm::BoltsPresent.Add(item);
	}
	for (int j3 = 0; j3 < count; j3++) {
		Swizzle_Pointer(&LightningStorm::BoltsPresent[j3]);
	}

	Ion_ChronoScreenEffect = NULL;
	return(hr);
}

// FUNCTION: GAMEMD 0x00539EA0
void IonStormClass::Set_Ion_Storm_Active(bool active)
{
	LightningStorm::Active = active;
}

// FUNCTION: GAMEMD 0x00539EB0
void IonStormClass::Ion_Storm_Begin(int duration, int deferment, Cell cell, HouseClass * owner)
{
#ifdef RA2_MODERN_BUILD
	if (cell == CELL_NONE) {
#else
	if (cell == Ion_CellNone) {
#endif
		while (!Map.In_Radar(cell)) {
			short y = Random_Pick(0, Map.MapRect.Height);
			short x = Random_Pick(0, Map.MapRect.Width);
			cell = Cell(x, y);
		}
	}
	LightningStorm::Coords = cell;
	LightningStorm::Owner = owner;
	if (LightningStorm::Active) {
		return;
	}
	if (deferment != 0) {
		if (LightningStorm::Deferment == 0 || LightningStorm::Deferment >= deferment) {
			LightningStorm::Deferment = deferment;
		}
		LightningStorm::Duration = duration;
		return;
	}
#ifdef RA2_MODERN_BUILD
	RadarEventClass::Create(static_cast<RadarEventType>(13), cell);
#else
	RadarEventClass_Create(13, cell);
#endif
	LightningStorm::Duration = duration;
#ifdef RA2_MODERN_BUILD
	LightningStorm::StartTime = Frame;
#else
	LightningStorm::StartTime = Unsorted::CurrentFrame;
#endif
	LightningStorm::Active = true;
	for (int i = 0; i < Houses.Count(); i++) {
		if (LightningStorm::Owner == NULL || !LightningStorm::Owner->Is_Ally(Houses[i])) {
			if (!Houses[i]->IsDefeated && !Session.MultiplayerObserver) {
				Houses[i]->Create_Radar_Outage(duration);
			}
		}
	}
	if (PlayerPtr) {
		PlayerPtr->RecalcRadar = true;
	}
	UpdateLighting();
	if (Rule->LightningPrintText) {
		int scheme = 3;
		if (PlayerPtr) {
			scheme = PlayerPtr->Scheme;
		}
		VocClass::PlayGlobal(Rule->StormSound, 1.0f, 0x2000);
		Session.Messages.Add_Message(NULL, 0, StringTable::LoadString("TXT_LIGHTNING_STORM", NULL, "D:\\ra2mdpost\\Ion.cpp", 0x213), scheme, TextPrintType(0x4046), 150, false);
	}
	Map.Flag_To_Redraw(GS_REDRAW_TACTICAL);
}

// FUNCTION: GAMEMD 0x0053A090
void IonStormClass::Ion_Storm_End(void)
{
	if (LightningStorm::Active) {
		LightningStorm::TimeToEnd = true;
	}
}

// FUNCTION: GAMEMD 0x0053A0B0
void Finish_Lightning_Storm(void)
{
	if (LightningStorm::Active) {
		LightningStorm::Active = false;
		LightningStorm::Owner = NULL;
#ifdef RA2_MODERN_BUILD
		LightningStorm::Coords = CELL_NONE;
#else
		LightningStorm::Coords = Ion_CellNone;
#endif
		UpdateLighting();
	}
}

// FUNCTION: GAMEMD 0x0053A0E0
bool LightningStorm::HasDeferment(void)
{
	return LightningStorm::Active || LightningStorm::Deferment > 0;
}

// FUNCTION: GAMEMD 0x0053A100
bool IonStormClass::Is_Ion_Storm_Active(void)
{
	return LightningStorm::Active;
}

// FUNCTION: GAMEMD 0x0053A110
bool Is_Nuke_Flash_Fading_In(void)
{
	return NukeFlash::Status == 1;
}

// FUNCTION: GAMEMD 0x0053A120
bool Is_Nuke_Flash_Fading_Out(void)
{
	return NukeFlash::Status == 2;
}

// FUNCTION: GAMEMD 0x0053A130
bool IonSensitivesShouldBeOffline(void)
{
	return false;
}

// FUNCTION: GAMEMD 0x0053A140
void IonStormClass::Lightning_Bolt(Cell cell)
{
	CellClass * cellptr = &Map[cell];
	int half = ((short const *)Rule->WeatherConBolts[0]->Get_Image_Data())[2] / 2;
#ifdef RA2_MODERN_BUILD
	int zz = Tactical::Pixel_To_Z_Lepton(half);
	int bheight = (cellptr->IsUnderBridge ? BRIDGE_LEPTON_HEIGHT : 0);
	Coord coord(cell, zz + bheight + cellptr->Height * LEVEL_LEPTON_H);
	if (coord != COORD_NONE) {
#else
	int zz = Tactical_Pixel_To_Z_Lepton(half);
	int bheight = (cellptr->IsUnderBridge ? Ion_BridgeLeptonHeight : 0);
	Coord coord(cell, zz + bheight + cellptr->Height * Ion_LevelLeptonHeight);
	if (coord != Ion_CoordNone) {
#endif
		AnimTypeClass const * type = Rule->WeatherConClouds.Pick(Scen->RandomNumber);
		AnimClass * anim = new AnimClass(type, coord, 0, 1, ShapeFlags_Type(0x600), 0, false);
		LightningStorm::CloudsManifesting.Add(anim);
		LightningStorm::CloudsPresent.Add(anim);
	}
}

// FUNCTION: GAMEMD 0x0053A300
void __fastcall Apply_Lightning_Strike(Coord coord)
{
	CellClass &cellptr = Map[coord];
	Coord center = Coord(cellptr.Cell_Coord());
	int pick = Scen->RandomNumber();
	AnimTypeClass const *type = Rule->WeatherConBolts[(unsigned)pick % Rule->WeatherConBolts.Count()];
	AnimClass *bolt = new AnimClass(type, center, 0, 1, ShapeFlags_Type(0x600), 0, false);
	LightningStorm::BoltsPresent.Add(bolt);

	Cell cell = cellptr.CellID;
	int level = cellptr.Height;
	Coord where(cell.X * CELL_LEPTON_W + CELL_LEPTON_W / 2, cell.Y * CELL_LEPTON_H + CELL_LEPTON_H / 2,
	            (cellptr.IsUnderBridge ? BRIDGE_LEPTON_HEIGHT : 0) + level * LEVEL_LEPTON_H);
	if (where == COORD_NONE) {
		return;
	}
	if (Rule->LightningSounds.Count() > 0) {
		int sound = Scen->RandomNumber();
		VocClass::PlayAt(Rule->LightningSounds[(unsigned)sound % Rule->LightningSounds.Count()], where, NULL);
	}
	LandType land = cellptr.Land_Type();
	int damage = Rule->LightningDamage;
	AnimTypeClass const *anim = Combat_Anim(damage, Rule->LightningWarhead, land, where);
	new AnimClass(anim, where, 0, 1, ShapeFlags_Type(0x2600), Get_Explosion_Z(where), false);

	bool changed = false;
	BuildingClass *building = cellptr.Cell_Building();
	TechnoClass *object = cellptr.Cell_Techno(Point2D(0, 0), false, NULL);
	bool sheltered = object != NULL && object->Fetch_RTTI() == RTTI_INFANTRY;
	if (building == NULL && object == NULL) {
		switch (cellptr.Land_Type()) {
		case LAND_ROAD:
		case LAND_ROCK:
		case LAND_WALL:
		case LAND_WEEDS:
			changed = true;
			break;
		}
	}
	Combat_Lighting(where, damage, Rule->LightningWarhead, false, 0);
	Explosion_Damage(where, damage, NULL, Rule->LightningWarhead, true, LightningStorm::Owner);
	if (building != cellptr.Cell_Building() || object != cellptr.Cell_Techno(Point2D(0, 0), false, NULL) ||
	    cellptr.Height != level) {
		changed = true;
	}
	if (!sheltered && changed) {
		int count = Random_Pick(2, 4);
		for (int index = 0; index < count; index++) {
			new AnimClass(Rule->MetallicDebris[Random_Pick(0, Rule->MetallicDebris.Count() - 1)], where, 0, 1,
			              ShapeFlags_Type(0x600), 0, false);
		}
	}
}

// FUNCTION: GAMEMD 0x0053A6C0
void IonStormClass::AI(void)
{
	int i;
	if (NukeFlash::Status == 1) {
#ifdef RA2_MODERN_BUILD
		if (NukeFlash::Duration != -1 && NukeFlash::StartTime + NukeFlash::Duration < Frame) {
#else
		if (NukeFlash::Duration != -1 && NukeFlash::StartTime + NukeFlash::Duration < Unsorted::CurrentFrame) {
#endif
			Fade_Out_Nuke_Flash();
		}
	} else if (NukeFlash::Status == 2) {
#ifdef RA2_MODERN_BUILD
		if (NukeFlash::Duration != -1 && NukeFlash::StartTime + NukeFlash::Duration < Frame) {
#else
		if (NukeFlash::Duration != -1 && NukeFlash::StartTime + NukeFlash::Duration < Unsorted::CurrentFrame) {
#endif
			NukeFlash::Status = 0;
		}
	}

	Update_Psychic_Dominator();
	Update_Chrono_Screen_Effect();

	if (LightningStorm::BoltsPresent.Count() > 0) {
		for (i = LightningStorm::BoltsPresent.Count() - 1; i >= 0; i--) {
			AnimClass const * anim = LightningStorm::BoltsPresent[i];
			if (anim->Animation.Fetch_Stage() >= ((short const *)anim->Class_Of()->Get_Image_Data())[3] / 2) {
				LightningStorm::BoltsPresent.Delete_Index(i);
			}
		}
	}

	for (i = LightningStorm::CloudsManifesting.Count() - 1; i >= 0; i--) {
		AnimClass const * anim = LightningStorm::CloudsManifesting[i];
		if (anim->Animation.Fetch_Stage() > ((short const *)anim->Class_Of()->Get_Image_Data())[3] / 2) {
			Apply_Lightning_Strike(anim->Center_Coord());
			LightningStorm::CloudsManifesting.Delete_Index(i);
		}
	}

	if (LightningStorm::CloudsPresent.Count() > 0) {
		for (i = LightningStorm::CloudsPresent.Count() - 1; i >= 0; i--) {
			AnimClass const * anim = LightningStorm::CloudsPresent[i];
			if (anim->Animation.Fetch_Stage() >= ((short const *)anim->Class_Of()->Get_Image_Data())[3] - 1) {
				LightningStorm::CloudsPresent.Delete_Index(i);
			}
		}
	} else if (LightningStorm::TimeToEnd) {
		Finish_Lightning_Storm();
		LightningStorm::TimeToEnd = false;
	}

	if (LightningStorm::Active && !LightningStorm::TimeToEnd) {
#ifdef RA2_MODERN_BUILD
		if (LightningStorm::Duration != -1 && LightningStorm::StartTime + LightningStorm::Duration < Frame) {
#else
		if (LightningStorm::Duration != -1 && LightningStorm::StartTime + LightningStorm::Duration < Unsorted::CurrentFrame) {
#endif
			LightningStorm::TimeToEnd = true;
			return;
		}
#ifdef RA2_MODERN_BUILD
		if (Frame % Rule->LightningHitDelay == 0) {
#else
		if (Unsorted::CurrentFrame % Rule->LightningHitDelay == 0) {
#endif
			IonStormClass::Lightning_Bolt(LightningStorm::Coords);
		}
#ifdef RA2_MODERN_BUILD
		if (Frame % Rule->LightningScatterDelay == 0) {
#else
		if (Unsorted::CurrentFrame % Rule->LightningScatterDelay == 0) {
#endif
			int spread = Rule->LightningCellSpread >> 1;
			int lo = -spread;
			int tries;
			Cell target;
			bool blocked;
			for (tries = 3; tries > 0; tries--) {
				target = LightningStorm::Coords;
				target.X += Scen->RandomNumber(lo, spread);
				target.Y += Scen->RandomNumber(lo, spread);
				blocked = false;
				for (i = 0; i < LightningStorm::CloudsPresent.Count(); i++) {
					Cell cc = LightningStorm::CloudsPresent[i]->Center_Coord().As_Cell();
					int dx = target.X - cc.X;
					if (dx < 0) dx = -dx;
					int dy = target.Y - cc.Y;
					if (dy < 0) dy = -dy;
					if (dx + dy < Rule->LightningSeparation) {
						blocked = true;
						break;
					}
				}
				if (Map.In_Radar(target) && !blocked) {
					break;
				}
			}
			if (tries > 0) {
				IonStormClass::Lightning_Bolt(target);
			}
		}
	} else if (LightningStorm::Deferment > 0) {
		LightningStorm::Deferment--;
		if (LightningStorm::Deferment == 0) {
			IonStormClass::Ion_Storm_Begin(LightningStorm::Duration, 0, LightningStorm::Coords, LightningStorm::Owner);
		} else if (LightningStorm::Deferment % 225 == 0 && Rule->LightningPrintText) {
			int scheme = 3;
			if (PlayerPtr) {
				scheme = PlayerPtr->Scheme;
			}
			VoxClass::Play("EVA_LightningStormCreated", -1, -1);
			Session.Messages.Add_Message(NULL, 0, StringTable::LoadString("TXT_LIGHTNING_STORM_APPROACHING", NULL, "D:\\ra2mdpost\\Ion.cpp", 0x3ce), scheme, TextPrintType(0x46), 150, false);
		}
	}
}

// FUNCTION: GAMEMD 0x0053AB50
void IonStormClass::Apply_Secondary_Effect(void)
{
	UpdateLighting();
	PlayerPtr->RecalcRadar = true;
}

// FUNCTION: GAMEMD 0x0053AB70
void Fade_In_Nuke_Flash(void)
{
	NukeFlash::Status = 1;
	NukeFlash::Duration = 30;
	NukeFlash::StartTime = Frame;
	Scen->AmbientChangeTimer = 1;
	Scen->DesiredAmbientLight = Scen->NukeAmbient;
	RecalcLighting(NORMAL_LIGHT * Scen->NukeLighting.RedTint / 100, NORMAL_LIGHT * Scen->NukeLighting.GreenTint / 100, NORMAL_LIGHT * Scen->NukeLighting.BlueTint / 100, 1);
	Map.Flag_To_Redraw(GS_REDRAW_TACTICAL);
}

// FUNCTION: GAMEMD 0x0053AC50
void Fade_Out_Nuke_Flash(void)
{
	NukeFlash::Status = 2;
	NukeFlash::Duration = 15;
#ifdef RA2_MODERN_BUILD
	NukeFlash::StartTime = Frame;
#else
	NukeFlash::StartTime = Unsorted::CurrentFrame;
#endif
	UpdateLighting();
	Map.Flag_To_Redraw(GS_REDRAW_TACTICAL);
}

// FUNCTION: GAMEMD 0x0053AC80
void __fastcall UpdateHashPalLighting(int r, int g, int b, bool tint)
{
	HashIterator it = {0, 0, false};
	DynamicVectorClass<ColorScheme *> * schemes;
	while ((schemes = GetPaletteSchemesFromIterator(&it)) != NULL) {
		int count = SchemeLibrary_Count();
		for (int i = 0; i < count; i++) {
			(*schemes)[i]->Converter->Apply_Tint(r, g, b, tint);
		}
	}
}

// FUNCTION: GAMEMD 0x0053AD00
void __fastcall RecalcLighting(int r, int g, int b, bool tint)
{
#ifdef RA2_MODERN_BUILD
	if (MTSimHost::Is_Sim_Loan_Active()) {
		MTSimHost::Defer_Palette_Tint(r, g, b, tint);
		Map.Update_Cell_Colors();
		MTSimHost::Defer_Tactical_Redraw();
		return;
	}
#endif
	int i;
	for (i = 0; i < TileDrawers.Count(); i++) {
		TileDrawers[i]->Apply_Tint(r, g, b, tint);
	}
	for (i = 0; i < ColorSchemes.Count(); i++) {
		ColorScheme * scheme = ColorSchemes[i];
		if (scheme->IntensityLevels > 1) {
			scheme->Converter->Apply_Tint(r, g, b, tint);
		}
	}
	UpdateHashPalLighting(r, g, b, tint);
	Map.Update_Cell_Colors();
	Map.Flag_To_Redraw(GS_REDRAW_TACTICAL);
}

// FUNCTION: GAMEMD 0x0053AE00
void Print_Lightning_Storm_Message(void)
{
	wchar_t const * text = StringTable::LoadString("Msg:LightningStormActive", NULL, "D:\\ra2mdpost\\Ion.cpp", 0x463);
	int scheme = 3;
	if (PlayerPtr) {
		scheme = PlayerPtr->Scheme;
	}
	Session.Messages.Add_Message(NULL, 0, text, scheme, TextPrintType(0x4046), 150, false);
}

// FUNCTION: GAMEMD 0x0053B400
bool Is_Psychic_Dominator_Active(void)
{
	return PsyDom::Status ? true : false;
}

// FUNCTION: GAMEMD 0x0053B410
void Print_Psychic_Dominator_Message(void)
{
	wchar_t const * text = StringTable::LoadString("Msg:DominatorActive", NULL, "D:\\ra2mdpost\\Ion.cpp", 0x53b);
	int scheme = 3;
	if (PlayerPtr) {
		scheme = PlayerPtr->Scheme;
	}
	Session.Messages.Add_Message(NULL, 0, text, scheme, TextPrintType(0x4046), 150, false);
}

// FUNCTION: GAMEMD 0x0053AE50
void __fastcall Start_Psychic_Dominator(HouseClass * owner, Cell cell)
{
	if (Rule->DominatorFirstAnim == NULL || Rule->DominatorSecondAnim == NULL) {
		return;
	}
	PsyDom::Coords = cell;
	PsyDom::Owner = owner;
	AnimTypeClass const * type = Rule->DominatorFirstAnim;
	Coord coord = Map[PsyDom::Coords].Center_Coord();
	coord.Z += 750;
	PsyDom::Anim = new AnimClass(type, coord, 0, 1, ShapeFlags_Type(0x600), 0, false);
	PsyDom::Status = 1;
	Scen->AmbientChangeTimer = 1;
	UpdateLighting();
}

void Fire_Psychic_Dominator(void);

static inline float Stage_Ratio(int stage, SHPStruct const * shape)
{
	return (float)stage / shape->Get_Count();
}

// FUNCTION: GAMEMD 0x0053AF40
void Update_Psychic_Dominator(void)
{
	AnimClass * anim;
	AnimTypeClass * type;
	switch (PsyDom::Status) {
		case 0:
			goto done;

		case 1:
			PsyDom::Status = 2;
			break;

		case 2:
			{
			anim = PsyDom::Anim;
			float ratio = Stage_Ratio(anim->Animation.Fetch_Stage(), (SHPStruct const *)PsyDom::Anim->Type->Get_Image_Data());
			if (ratio >= Rule->DominatorFireAtPercentage * 0.01) {
				PsyDom::Status = 3;
				Fire_Psychic_Dominator();
			}
			}
			break;

		case 3:
			anim = PsyDom::Anim;
			type = anim->Type;
			if (((SHPStruct const *)type->Get_Image_Data())->Count - anim->Animation.Fetch_Stage() <= 10) {
				PsyDom::Status = 4;
			}
			break;

		case 4:
			anim = PsyDom::Anim;
			type = anim->Type;
			if (((SHPStruct const *)type->Get_Image_Data())->Count - anim->Animation.Fetch_Stage() <= 1) {
				PsyDom::Status = 5;
#ifdef RA2_MODERN_BUILD
				PsyDom::Coords = CELL_NONE;
#else
				PsyDom::Coords = Ion_CellNone;
#endif
				PsyDom::Anim = NULL;
				UpdateLighting();
			}
			break;

		case 5:
			if (Scen->DesiredAmbientLight == Scen->CurrentAmbientLight) {
				PsyDom::Status = 0;
			}
			break;
	}
done:;
}


// FUNCTION: GAMEMD 0x0053B080
void Fire_Psychic_Dominator(void)
{
	IonBlastClass * blast = new IonBlastClass(Map[PsyDom::Coords].Center_Coord());
	blast->DisableIonBeam = 1;
	AnimTypeClass const * type = Rule->DominatorSecondAnim;
	Coord coord = Map[PsyDom::Coords].Center_Coord();
	PsyDom::Anim = new AnimClass(type, coord, 0, 1, ShapeFlags_Type(0x600), 0, false);
	MapClass::DamageArea(coord, Rule->DominatorDamage, NULL, Rule->DominatorWarhead, true, LightningStorm::Owner);
#ifdef RA2_MODERN_BUILD
	int count = MapClass::RadiusCount[Rule->DominatorCaptureRange < 10 ? Rule->DominatorCaptureRange : 10];
#else
	int count = Map_CellSpreadRadiusCounts[Rule->DominatorCaptureRange < 10 ? Rule->DominatorCaptureRange : 10];
#endif
	DynamicVectorClass<TechnoClass *> victims;
	for (int n = 0; n < count; n++) {
		Cell const * ptr = &Unsorted::CellSpreadTable[n];
		Cell entry = *ptr;
		TechnoClass * techno = Map[entry + PsyDom::Coords].Cell_Techno(Point2D(0, 0), false, NULL);
		while (techno != NULL) {
			if (techno->Fetch_RTTI() != RTTI_BUILDING && !techno->Techno_Type_Class()->ImmuneToPsionics && !techno->IsIronCurtained() && !techno->Techno_Type_Class()->BalloonHover && !techno->In_Air()) {
				if (techno->MindControlledBy != NULL) {
					techno->MindControlledBy->CaptureManager->FreeUnit(techno);
				}
				techno->Captured(PsyDom::Owner, true);
				techno->MindControlledByAUnit = true;
				int ring = techno->Techno_Type_Class()->MindControlRingOffset;
				Coord center = techno->Center_Coord() + Coord(0, 0, ring);
				AnimClass * anim = new AnimClass(Rule->PermaControlledAnimationType, center, 0, 1, ShapeFlags_Type(0x600), 0, false);
				techno->MindControlRingAnim = anim;
				if (anim != NULL) {
					anim->Attach_To(techno);
				}
				victims.Add(techno);
			}
			if (techno->Next == NULL) {
				break;
			}
			techno = As_Techno(techno->Next);
		}
	}
	if (!PsyDom::Owner->Is_Human_Player()) {
		for (int i = victims.Count() - 1; i >= 0; i--) {
			victims[i]->QueueMission(MISSION_HUNT, false);
		}
	}
}

// FUNCTION: GAMEMD 0x0053B3F0
void Psychic_Dominator_No_Op(void)
{
}

#include "dsurface.h"

#ifndef RA2_MODERN_BUILD
extern DSurface * Ion_ChronoCaptureSurface;
#endif
extern float Ion_ChronoSwirlAngle;
extern float Ion_ChronoSwirlAngularVelocity;

extern bool Ion_RenderingChronoCapture;
#ifdef RA2_MODERN_BUILD
extern Surface * Ion_SavedCompositeSurface;
#else
extern DSurface * Ion_SavedCompositeSurface;
#endif
extern int Ion_ChronoEffectDuration;
extern bool Ion_ChronoInputWasLocked;
extern AudioController Ion_ChronoAudioController;
void __fastcall Hold_Scenario(int seconds);
void Release_Scenario(void);
void __fastcall SetVoicesEnabled(bool enabled);
void __fastcall Remove_Speech_Hold(void);
void __fastcall Draw_Chrono_Swirl(bool forward);
void Capture_Chrono_Screen(void);
void Release_Chrono_Screen(void);

void Audio_Stop_Events(void);
void __fastcall Speech_Stop(bool);
void Lock_Scenario_Input(void);
#ifndef RA2_MODERN_BUILD
void Add_Speech_Hold(void);
#endif

// FUNCTION: GAMEMD 0x0053B460
void __fastcall Start_Chrono_Screen_Effect(int duration)
{
#ifdef RA2_MODERN_BUILD
	if (MTSimHost::Is_On_Sim_Thread()) {
		MTSimHost::Run_On_Main_Thread([duration]() { Start_Chrono_Screen_Effect(duration); });
		return;
	}
#endif
	if (duration > 0) {
		Capture_Chrono_Screen();
		Ion_ChronoFramesRemaining = duration;
		Ion_ChronoEffectDuration = duration;
		Ion_ChronoEffectStage = 1;
		Audio_Stop_Events();
		Speech_Stop(true);
		Ion_ChronoAudioController.Init();
		VocClass::PlayGlobal(Rule->LetsDoTheTimeWarpOutAgain, 1.0f, 0x2000, &Ion_ChronoAudioController);
		SetVoicesEnabled(false);
		Ion_ChronoInputWasLocked = Scen->IsInputLocked;
		Lock_Scenario_Input();
		Add_Speech_Hold();
	}
}

// FUNCTION: GAMEMD 0x0053B560
void Update_Chrono_Screen_Effect(void)
{
#ifdef RA2_MODERN_BUILD
	if (MTSimHost::Is_On_Sim_Thread()) {
		MTSimHost::Run_On_Main_Thread([]() { Update_Chrono_Screen_Effect(); });
		return;
	}
#endif
	switch (Ion_ChronoEffectStage) {
	case 0:
		goto done;
	case 1:
		Draw_Chrono_Swirl(false);
		if (--Ion_ChronoFramesRemaining == 0) {
			Ion_ChronoEffectStage = 2;
			Ion_ChronoFramesRemaining = 45;
		}
		break;
	case 2:
#ifdef RA2_MODERN_BUILD
		CompositeSurface->Fill_Rect(TacticalRect, TacticalRect, DSurface::Build_Hicolor_Pixel(255, 255, 255));
#else
		DSurface::Composite->Fill_Rect(DSurface::ViewBounds, DSurface::ViewBounds, DSurface::Build_Hicolor_Pixel(255, 255, 255));
#endif
		Ion_ChronoFramesRemaining--;
		if (Ion_ChronoFramesRemaining == 1) {
			Hold_Scenario(0);
		}
		if (Ion_ChronoFramesRemaining == 0) {
			Map.Flag_To_Redraw(GS_REDRAW_ALL);
#ifdef RA2_MODERN_BUILD
			Ion_ChronoScreenEffect->Fill(0);
			Ion_SavedCompositeSurface = CompositeSurface;
			CompositeSurface = Ion_ChronoScreenEffect;
#else
			Ion_ChronoCaptureSurface->Fill(0);
			Ion_SavedCompositeSurface = DSurface::Composite;
			DSurface::Composite = Ion_ChronoCaptureSurface;
#endif
			Ion_ChronoEffectStage = 0;
			Ion_RenderingChronoCapture = true;
			Map.Render();
			Ion_RenderingChronoCapture = false;
#ifdef RA2_MODERN_BUILD
			CompositeSurface = Ion_SavedCompositeSurface;
#else
			DSurface::Composite = Ion_SavedCompositeSurface;
#endif
			Ion_ChronoFramesRemaining = Ion_ChronoEffectDuration;
			Ion_ChronoEffectStage = 3;
			SetVoicesEnabled(true);
			Ion_ChronoAudioController.EndLooping();
			VocClass::PlayGlobal(Rule->LetsDoTheTimeWarpInAgain, 1.0f, 0x2000, &Ion_ChronoAudioController);
			SetVoicesEnabled(false);
		}
		break;
	case 3:
		Draw_Chrono_Swirl(true);
		if (--Ion_ChronoFramesRemaining == 0) {
			Release_Scenario();
			Ion_ChronoAudioController.EndLooping();
			Ion_ChronoAudioController.SetEvent(NULL, NULL);
			Ion_ChronoAudioController.Shutdown();
			SetVoicesEnabled(true);
			Remove_Speech_Hold();
			if (!Ion_ChronoInputWasLocked) {
				Unlock_Scenario_Input();
			}
			Ion_ChronoEffectStage = 0;
#ifdef RA2_MODERN_BUILD
			CompositeSurface->Blit_From(*Ion_ChronoScreenEffect, false, true);
#else
			DSurface::Composite->Blit_From(*Ion_ChronoCaptureSurface, false, true);
#endif
			Release_Chrono_Screen();
			Map.Flag_To_Redraw(GS_REDRAW_ALL);
		}
		break;
	}
done:;
}

extern int GScreen_TabBarHeight;

// FUNCTION: GAMEMD 0x0053B780
void __fastcall Draw_Chrono_White_Fade(DSurface * surface)
{
	if (Ion_ChronoEffectStage != 3) {
		return;
	}
	int width = surface->Get_Width();
	int height = surface->Get_Height();
	int pad = (surface->Stride() - width * 2) / 2;
	height -= GScreen_TabBarHeight;
	void * buffer = surface->Lock(Point2D(0, 0));
	unsigned short alpha = Ion_ChronoFramesRemaining * 255 / Ion_ChronoEffectDuration;
	switch (DSurface::Get_Primary_Color_Mode()) {
	case 1: {
		int row;
		int col;
		unsigned short * dest = (unsigned short *)buffer;
		unsigned short * source = dest;
		for (row = height; row > 0; row--) {
			for (col = width; col > 0; col--) {
				unsigned short pixel = *source;
				unsigned short r = pixel >> 11;
				unsigned short g = (pixel >> 6) & 0x1F;
				unsigned short b = pixel & 0x3F;
				r += ((0x1F - r) * alpha) >> 8;
				g += ((0x1F - g) * alpha) >> 8;
				b += ((0x3F - b) * alpha) >> 8;
				*dest++ = (r << 11) | (g << 6) | b;
				source++;
			}
			dest += pad;
			source += pad;
		}
		break;
	}
	case 2: {
		int row;
		int col;
		unsigned short * dest = (unsigned short *)buffer;
		unsigned short * source = dest;
		for (row = height; row > 0; row--) {
			for (col = width; col > 0; col--) {
				unsigned short pixel = *source;
				unsigned short r = pixel >> 11;
				unsigned short g = (pixel >> 5) & 0x3F;
				unsigned short b = pixel & 0x1F;
				r += ((0x1F - r) * alpha) >> 8;
				g += ((0x3F - g) * alpha) >> 8;
				b += ((0x1F - b) * alpha) >> 8;
				*dest++ = (r << 11) | (g << 5) | b;
				source++;
			}
			dest += pad;
			source += pad;
		}
		break;
	}
	default: {
		int row;
		int col;
		unsigned short * dest = (unsigned short *)buffer;
		unsigned short * source = dest;
		for (row = height; row > 0; row--) {
			for (col = width; col > 0; col--) {
				unsigned short pixel = *source;
				unsigned short r = (pixel >> 10) & 0x1F;
				unsigned short g = (pixel >> 5) & 0x1F;
				unsigned short b = pixel & 0x1F;
				r += ((0x1F - r) * alpha) >> 8;
				g += ((0x1F - g) * alpha) >> 8;
				b += ((0x1F - b) * alpha) >> 8;
				*dest++ = (r << 10) | (g << 5) | b;
				source++;
			}
			dest += pad;
			source += pad;
		}
		break;
	}
	}
	surface->Unlock();
}

// FUNCTION: GAMEMD 0x0053BAD0
bool Is_Chrono_Screen_Effect_Active(void)
{
	return Ion_ChronoEffectStage != 0;
}

// FUNCTION: GAMEMD 0x0053BAE0
bool Chrono_Effect_Overrides_Display(void)
{
	return Ion_ChronoEffectStage != 0;
}



// FUNCTION: GAMEMD 0x0053BAF0
void Capture_Chrono_Screen(void)
{
#ifdef RA2_MODERN_BUILD
	if (Ion_ChronoScreenEffect != NULL) {
		delete Ion_ChronoScreenEffect;
		Ion_ChronoScreenEffect = NULL;
	}
	Ion_ChronoScreenEffect = new DSurface(CompositeSurface->Get_Width(), CompositeSurface->Get_Height(), true, false);
	Ion_ChronoScreenEffect->Blit_From(*CompositeSurface, false, true);
#else
	if (Ion_ChronoCaptureSurface != NULL) {
		delete Ion_ChronoCaptureSurface;
		Ion_ChronoCaptureSurface = NULL;
	}
	Ion_ChronoCaptureSurface = new DSurface(DSurface::Composite->Get_Width(), DSurface::Composite->Get_Height(), true, false);
	Ion_ChronoCaptureSurface->Blit_From(*DSurface::Composite, false, true);
#endif
	Ion_ChronoSwirlAngle = 0;
	Ion_ChronoSwirlAngularVelocity = 0;
}

// FUNCTION: GAMEMD 0x0053BB80
void Release_Chrono_Screen(void)
{
#ifdef RA2_MODERN_BUILD
	if (Ion_ChronoScreenEffect != NULL) {
		delete Ion_ChronoScreenEffect;
	}
	Ion_ChronoScreenEffect = NULL;
#else
	if (Ion_ChronoCaptureSurface != NULL) {
		delete Ion_ChronoCaptureSurface;
	}
	Ion_ChronoCaptureSurface = NULL;
#endif
}

void __fastcall Draw_Chrono_Swirl_565(unsigned short * dest, unsigned short const * source,
	unsigned short alpha, int width, int height, int dest_pad, int source_stride);

// FUNCTION: GAMEMD 0x0053BBA0
void __fastcall Draw_Chrono_Swirl(bool forward)
{
#ifdef RA2_MODERN_BUILD
	int width = Ion_ChronoScreenEffect->Get_Width();
	int height = Ion_ChronoScreenEffect->Get_Height() - GScreen_TabBarHeight;
	int bytes_per_pixel = Ion_ChronoScreenEffect->Bytes_Per_Pixel();
	int source_stride = Ion_ChronoScreenEffect->Stride() / bytes_per_pixel;
	int dest_pad = (CompositeSurface->Stride() - width * bytes_per_pixel) / bytes_per_pixel;
	unsigned short * dest = (unsigned short *)CompositeSurface->Lock(Point2D(0, 0));
	unsigned short const * source = (unsigned short const *)Ion_ChronoScreenEffect->Lock(Point2D(0, 0));
#else
	int width = Ion_ChronoCaptureSurface->Get_Width();
	int height = Ion_ChronoCaptureSurface->Get_Height() - GScreen_TabBarHeight;
	int bytes_per_pixel = Ion_ChronoCaptureSurface->Bytes_Per_Pixel();
	int source_stride = Ion_ChronoCaptureSurface->Stride() / bytes_per_pixel;
	int dest_pad = (DSurface::Composite->Stride() - width * bytes_per_pixel) / bytes_per_pixel;
	unsigned short * dest = (unsigned short *)DSurface::Composite->Lock(Point2D(0, 0));
	unsigned short const * source = (unsigned short const *)Ion_ChronoCaptureSurface->Lock(Point2D(0, 0));
#endif

	if (dest != NULL && source != NULL) {
		Ion_ChronoSwirlAngularVelocity = 0.0f;
		Ion_ChronoSwirlAngle = 0.0f;
		int step;
		if (!forward) {
			step = Ion_ChronoEffectDuration - Ion_ChronoFramesRemaining;
		} else {
			step = Ion_ChronoFramesRemaining;
		}
		for (int i = 0; i < step; i++) {
			Ion_ChronoSwirlAngularVelocity += 0.002;
			Ion_ChronoSwirlAngle += Ion_ChronoSwirlAngularVelocity;
		}
		unsigned short alpha = step * 255 / Ion_ChronoEffectDuration;

		switch (DSurface::Get_Primary_Color_Mode()) {
		case COLORMODE_565:
			Draw_Chrono_Swirl_565(dest, source, alpha, width, height, dest_pad, source_stride);
			break;

		case COLORMODE_556:
		{
			unsigned short * output = dest;
			float center_x = float(width / 2);
			float center_y = float(height / 2);
			float radius_squared = center_x * center_x + center_y * center_y;
			float y = -center_y;
			for (int row = height; row > 0; row--) {
				float x = -center_x;
				for (int col = width; col > 0; col--) {
					float falloff = (1.0f - (x * x + y * y) / radius_squared) * 5.0f;
					float angle = falloff * falloff;
					angle *= Ion_ChronoSwirlAngle;
					float cosine = fastmath::cosf(angle);
					float sine = fastmath::sinf(angle);
					int source_x = WWMath::Float_To_Long(cosine * x + sine * y + center_x);
					int source_y = WWMath::Float_To_Long(cosine * y - sine * x + center_y);

					if (source_x < 0) {
						source_x = 0;
					} else if (source_x >= width) {
						source_x = width - 1;
					}
					if (source_y < 0) {
						source_y = 0;
					} else if (source_y >= height) {
						source_y = height - 1;
					}

					unsigned short const * pixel_source = source + source_y * source_stride + source_x;
					unsigned short red = *pixel_source >> 11;
					unsigned short green = (*pixel_source >> 6) & 0x1F;
					unsigned short blue = *pixel_source & 0x3F;
					red += ((0x1F - red) * alpha) >> 8;
					green += ((0x1F - green) * alpha) >> 8;
					blue += ((0x3F - blue) * alpha) >> 8;
					*output++ = (red << 11) | (green << 6) | blue;
					x += 1.0f;
				}
				y += 1.0f;
				output += dest_pad;
			}
			break;
		}

		default:
		{
			unsigned short * output = dest;
			float center_x = float(width / 2);
			float center_y = float(height / 2);
			float radius_squared = center_x * center_x + center_y * center_y;
			float y = -center_y;
			for (int row = height; row > 0; row--) {
				float x = -center_x;
				for (int col = width; col > 0; col--) {
					float falloff = (1.0f - (x * x + y * y) / radius_squared) * 5.0f;
					float angle = falloff * falloff;
					angle *= Ion_ChronoSwirlAngle;
					float cosine = fastmath::cosf(angle);
					float sine = fastmath::sinf(angle);
					int source_x = WWMath::Float_To_Long(cosine * x + sine * y + center_x);
					int source_y = WWMath::Float_To_Long(cosine * y - sine * x + center_y);

					if (source_x < 0) {
						source_x = 0;
					} else if (source_x >= width) {
						source_x = width - 1;
					}
					if (source_y < 0) {
						source_y = 0;
					} else if (source_y >= height) {
						source_y = height - 1;
					}

					unsigned short const * pixel_source = source + source_y * source_stride + source_x;
					unsigned short red = (*pixel_source >> 10) & 0x1F;
					unsigned short green = (*pixel_source >> 5) & 0x1F;
					unsigned short blue = *pixel_source & 0x1F;
					red += ((0x1F - red) * alpha) >> 8;
					green += ((0x1F - green) * alpha) >> 8;
					blue += ((0x1F - blue) * alpha) >> 8;
					*output++ = (red << 10) | (green << 5) | blue;
					x += 1.0f;
				}
				y += 1.0f;
				output += dest_pad;
			}
			break;
		}
		}
	}

#ifdef RA2_MODERN_BUILD
	Ion_ChronoScreenEffect->Unlock();
	CompositeSurface->Unlock();
#else
	Ion_ChronoCaptureSurface->Unlock();
	DSurface::Composite->Unlock();
#endif
}

// FUNCTION: GAMEMD 0x0053C0A0
void __fastcall Draw_Chrono_Swirl_565(unsigned short * dest, unsigned short const * source,
	unsigned short alpha, int width, int height, int dest_pad, int source_stride)
{
	float center_x = float(width / 2);
	float center_y = float(height / 2);
	float radius_squared = center_x * center_x + center_y * center_y;
	float y = -center_y;

	for (int row = height; row > 0; row--) {
		float x = -center_x;
		for (int col = width; col > 0; col--) {
			float falloff = (1.0f - (x * x + y * y) / radius_squared) * 5.0f;
			float angle = Ion_ChronoSwirlAngle * falloff * falloff;
			float cosine = fastmath::cosf(angle);
			float sine = fastmath::sinf(angle);
			int source_x = WWMath::Float_To_Long(cosine * x + sine * y + center_x);
			int source_y = WWMath::Float_To_Long(cosine * y - sine * x + center_y);

			if (source_x < 0) {
				source_x = 0;
			} else if (source_x >= width) {
				source_x = width - 1;
			}
			if (source_y < 0) {
				source_y = 0;
			} else if (source_y >= height) {
				source_y = height - 1;
			}

			unsigned short const * pixel = source + source_y * source_stride + source_x;
			unsigned short red = *pixel >> 11;
			unsigned short green = (*pixel >> 5) & 0x3F;
			unsigned short blue = *pixel & 0x1F;
			red += ((0x1F - red) * alpha) >> 8;
			green += ((0x3F - green) * alpha) >> 8;
			blue += ((0x1F - blue) * alpha) >> 8;
			*dest++ = (red << 11) | (green << 5) | blue;
			x += 1.0f;
		}
		dest += dest_pad;
		y += 1.0f;
	}
}

// FUNCTION: GAMEMD 0x0053C280
void __fastcall UpdateLighting(void)
{
	if (NukeFlash::Status != 1 && Ion_ChronoEffectStage == 0) {
		if (LightningStorm::Active) {
			Scen->DesiredAmbientLight = Scen->IonAmbientLight;
			RecalcLighting(Scen->IonLighting.RedTint * 1000 / 100, Scen->IonLighting.GreenTint * 1000 / 100, Scen->IonLighting.BlueTint * 1000 / 100, true);
		} else if (PsyDom::Status != 0 && PsyDom::Status != 5) {
			Scen->DesiredAmbientLight = Scen->DominatorAmbient;
			RecalcLighting(Scen->DominatorLighting.RedTint * 1000 / 100, Scen->DominatorLighting.GreenTint * 1000 / 100, Scen->DominatorLighting.BlueTint * 1000 / 100, true);
		} else {
			Scen->DesiredAmbientLight = Scen->AmbientLight;
			RecalcLighting(-1, -1, -1, false);
		}
	} else {
		Scen->DesiredAmbientLight = Scen->NukeAmbient;
		RecalcLighting(Scen->NukeLighting.RedTint * 1000 / 100, Scen->NukeLighting.GreenTint * 1000 / 100, Scen->NukeLighting.BlueTint * 1000 / 100, true);
	}
}

// FUNCTION: GAMEMD 0x0053C450
bool TechnoClass::CanBePermaMindControlled(void) const
{
	if (this == NULL) {
		return false;
	}
	if (Fetch_RTTI() == RTTI_BUILDING) {
		return false;
	}
	if (Techno_Type_Class()->ImmuneToPsionics) {
		return false;
	}
	if (IsIronCurtained()) {
		return false;
	}
	if (Techno_Type_Class()->BalloonHover) {
		return false;
	}
	if (In_Air() != false) return false;
	return true;
}

// TEMPLATE: GAMEMD 0x0053C4C0
// ?Clear@?$DynamicVectorClass@PBVAnimClass@@@@UAEXXZ
// TEMPLATE: GAMEMD 0x0053C4F0
// ?ID@?$DynamicVectorClass@PBVAnimClass@@@@UAEHPBQBVAnimClass@@@Z
// TEMPLATE: GAMEMD 0x0053C510
// ?GetItem@?$VectorClass@PBVAnimClass@@@@UBEPBVAnimClass@@H@Z
// TEMPLATE: GAMEMD 0x0053C520
// ??8?$VectorClass@PBVAnimClass@@@@UBE_NABV0@@Z
// TEMPLATE: GAMEMD 0x0053C560
// ?Resize@?$VectorClass@PBVAnimClass@@@@UAE_NHPBQBVAnimClass@@@Z
// TEMPLATE: GAMEMD 0x0053C610
// ?Clear@?$VectorClass@PBVAnimClass@@@@UAEXXZ
// TEMPLATE: GAMEMD 0x0053C640
// ?ID@?$VectorClass@PBVAnimClass@@@@UAEHABQBVAnimClass@@@Z
// TEMPLATE: GAMEMD 0x0053C680
// ?ID@?$VectorClass@PBVAnimClass@@@@UAEHPBQBVAnimClass@@@Z
// TEMPLATE: GAMEMD 0x0053C6A0
// ?Resize@?$DynamicVectorClass@PBVAnimClass@@@@UAE_NHPBQBVAnimClass@@@Z
// TEMPLATE: GAMEMD 0x0053C750
// ?ID@?$DynamicVectorClass@PBVAnimClass@@@@UAEHABQBVAnimClass@@@Z
// SYNTHETIC: GAMEMD 0x0053C780
// ??_G?$VectorClass@PBVAnimClass@@@@UAEPAXI@Z
// SYNTHETIC: GAMEMD 0x0053C7D0
// ??_G?$DynamicVectorClass@PBVAnimClass@@@@UAEPAXI@Z
template class DynamicVectorClass<AnimClass const *>;
template class VectorClass<AnimClass const *>;

#include <math.h>

int LightningStorm::StartTime = -1;
int LightningStorm::Duration = -1;
int NukeFlash::StartTime = -1;
int NukeFlash::Duration = -1;

AudioController Ion_ChronoAudioController;
bool Ion_RenderingChronoCapture;
int Ion_ChronoFramesRemaining;
#ifdef RA2_MODERN_BUILD
DSurface * Ion_ChronoScreenEffect;
#else
ScreenEffect * Ion_ChronoScreenEffect;
#endif
float Ion_ChronoSwirlAngle;
float Ion_ChronoSwirlAngularVelocity;
int Ion_ChronoEffectDuration;
#ifdef RA2_MODERN_BUILD
Surface * Ion_SavedCompositeSurface;
#else
DSurface * Ion_SavedCompositeSurface;
#endif
int Ion_ChronoEffectStage;
bool Ion_ChronoInputWasLocked;
bool LightningStorm::Active;
int LightningStorm::Deferment;
int NukeFlash::Status;
int PsyDom::Status;
AnimClass * PsyDom::Anim;
HouseClass * PsyDom::Owner;
HouseClass * LightningStorm::Owner;
bool LightningStorm::TimeToEnd;
