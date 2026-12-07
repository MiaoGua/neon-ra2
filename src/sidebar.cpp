// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#include "always.h"
#include "rect.h"
#include "geometry.h"
#include "sidebar.h"
#include "_bench.h"
#include "_convert.h"
#include "_map.h"
#include "_mixfile.h"
#include "_rtti.h"
#include "_rules.h"
#include "_surface.h"
#include "_tooltip.h"
#include "bench.h"
#include "building.h"
#include "cctooltip.h"
#include "conquer.h"
#include "convert.h"
#include "data.h"
#include "dialog.h"
#include "draw.h"
#include "dsurface.h"
#include "event.h"
#include "factory.h"
#include "font.h"
#include "globals.h"
#include "goptions.h"
#include "house.h"
#include "houstype.h"
#include "incdec.h"
#include "language\language.h"
#include "map.h"
#include "mixfile.h"
#include "movie.h"
#include "palette.h"
#include "queue.h"
#include "rect.h"
#include "_rect.h"
#include "rules.h"
#include "scenario.h"
#include "session.h"
#include "scheme.h"
#include "shapeset.h"
#include "smartptr.h"
#include "cast.h"
#undef LoadString
#include "stringtable.h"
#include "super.h"
#include "suprtype.h"
#include "surface.h"
#include "voc.h"
#include "vox.h"
#include "wolapi/wolapi.h"
#include "bench.hh"
#include "color.hh"
#include <cmath>
#ifdef RA2_MODERN_BUILD

#include "bitfont.h"
#include "ownrdraw.h"
#include "windlg.h"
#endif

// SYNTHETIC: GAMEMD 0x006A4A00 SYMBOL
// _$E2
// SYNTHETIC: GAMEMD 0x006A4A20 SYMBOL
// _$E5
// SYNTHETIC: GAMEMD 0x006A4A50 SYMBOL
// _$E8
// SYNTHETIC: GAMEMD 0x006A4A70 SYMBOL
// _$E11
// SYNTHETIC: GAMEMD 0x006A4A90 SYMBOL
// _$E14
// SYNTHETIC: GAMEMD 0x006A4AB0 SYMBOL
// _$E17
// SYNTHETIC: GAMEMD 0x006A4AD0 SYMBOL
// _$E20
// SYNTHETIC: GAMEMD 0x006A4AF0 SYMBOL
// _$E23
// SYNTHETIC: GAMEMD 0x006A4B30 SYMBOL
// _$E26
// SYNTHETIC: GAMEMD 0x006A4B60 SYMBOL
// _$E29
// SYNTHETIC: GAMEMD 0x006A4B90 SYMBOL
// _$E32
// SYNTHETIC: GAMEMD 0x006A4BC0 SYMBOL
// _$E35
// SYNTHETIC: GAMEMD 0x006A4BD0 SYMBOL
// _$E38
// SYNTHETIC: GAMEMD 0x006A4BF0 SYMBOL
// _$E41

// FUNCTION: GAMEMD 0x006AACB0
SidebarClass::StripClass::SelectClass::SelectClass(void) :
	ControlClass(0, 0, 0, 60, 48, LEFTPRESS|RIGHTPRESS|LEFTUP),
	Strip(0),
	Index(0)
{
}

// SYNTHETIC: GAMEMD 0x006A4C10 SYMBOL
// _$E174
// SYNTHETIC: GAMEMD 0x006A4C40 SYMBOL
// _$E171
SidebarClass::SBGadgetClass SidebarClass::Background;

// FUNCTION: GAMEMD 0x006A4E40
SidebarClass::SBGadgetClass::SBGadgetClass(void) :
	GadgetClass(0, 0, 1, 1, LEFTUP)
{
}

// SYNTHETIC: GAMEMD 0x006A4C60 SYMBOL
// _$E180
// SYNTHETIC: GAMEMD 0x006A4C80 SYMBOL
// _$E177
ShapeButtonClass SidebarClass::Power;
// SYNTHETIC: GAMEMD 0x006A4CA0 SYMBOL
// _$E185
// SYNTHETIC: GAMEMD 0x006A4CC0 SYMBOL
// _$E183
ShapeButtonClass SidebarClass::Repair;
// SYNTHETIC: GAMEMD 0x006A4CE0 SYMBOL
// _$E190
// SYNTHETIC: GAMEMD 0x006A4D10 SYMBOL
// _$E188
ShapeButtonClass SidebarClass::TabButtons[4];
// SYNTHETIC: GAMEMD 0x006A4D40 SYMBOL
// _$E195
// SYNTHETIC: GAMEMD 0x006A4D60 SYMBOL
// _$E193
ShapeButtonClass SidebarClass::Upgrade;
// SYNTHETIC: GAMEMD 0x006A4D80 SYMBOL
// _$E200
// SYNTHETIC: GAMEMD 0x006A4DA0 SYMBOL
// _$E198
ShapeButtonClass SidebarClass::Waypoint;

// SYNTHETIC: GAMEMD 0x006A4DC0 SYMBOL
// _$E205
// SYNTHETIC: GAMEMD 0x006A4E10 SYMBOL
// _$E203
SidebarClass::StripClass::SelectClass SidebarClass::StripClass::SelectButton[SidebarClass::StripClass::SELECT_BUTTONS];

// FUNCTION: GAMEMD 0x006A4E60
SidebarClass::SidebarClass(void) :
	BASECLASS(),
	ActiveTabIndex(0),
	unknown_53A0(0),
	IsCameoText(false),
	IsSidebarActive(false),
	IsToRedraw(true),
	IsToRedrawCredits(false),
	IsRepairActive(false),
	IsSellButtonActive(false)
{
	for (int index = 0; index < STRIPS; index++) {
		new (&Column[index]) StripClass(InitClass());
	}
}

// FUNCTION: GAMEMD 0x006A4F20
SidebarClass::SidebarClass(NoInitClass const & x) :
	BASECLASS(x)
{
}

// FUNCTION: GAMEMD 0x006A4FF0
void SidebarClass::Toggle_Cameo_Text(bool state)
{
}


struct FileSystem {
	static void const * LoadFile(char const * name, bool flag);
	static void const * DARKEN_SHP;
	static void * GCLOCK2_SHP;
	static void * __fastcall LoadWholeFileEx(char const * name, bool & allocated);
};

void const * FileSystem::DARKEN_SHP;
void * FileSystem::GCLOCK2_SHP;

// FUNCTION: GAMEMD 0x006A5000
void SidebarClass::One_Time(void)
{
	BASECLASS::One_Time();

	for (int index = 0; index < STRIPS; index++) {
		Column[index].One_Time(index);
	}
}

// FUNCTION: GAMEMD 0x006A5030
void SidebarClass::Init_Clear(void)
{
	BASECLASS::Init_Clear();

	IsToRedraw = true;
	IsSellButtonActive = false;
	IsRepairActive = false;

	for (int index = 0; index < STRIPS; index++) {
		Column[index].Init_Clear();
	}

	ActiveTabIndex = 0;
	unknown_53A0 = 0;
	Activate(false);
}

int Sidebar_RepairButtonY;
int Sidebar_SellButtonOffsetX;
int Sidebar_TabButtonsY;
int Sidebar_TabButtonSpacing;
int Sidebar_CameoStripY;
int Sidebar_CameoColumnWidth;
int Sidebar_CameoRowHeight;

// FUNCTION: GAMEMD 0x006A5090
void SidebarClass::SetControlSpacing(void)
{
	int side = Scen->PlayerSideIndex;

	if (side == 0) {
		int y = SidebarRect.Y;
		Sidebar_SellButtonOffsetX = 0x40;
		Sidebar_TabButtonSpacing = 0x1d;
		Sidebar_CameoColumnWidth = 0x3f;
		int repair_y = y + 8;
		Sidebar_RepairButtonY = repair_y;
		int tabs_y = Sidebar_RepairButtonY + 0x1f;
		Sidebar_TabButtonsY = tabs_y;
		int cameos_y = Sidebar_TabButtonsY + 0x1e;
		Sidebar_CameoStripY = cameos_y;
	} else {
		int y;
		if (side == 1) {
			y = SidebarRect.Y + 7;
		} else {
			y = SidebarRect.Y + 7;
		}
		Sidebar_RepairButtonY = y;
		int tabs_y = y + 0x20;
		Sidebar_TabButtonsY = tabs_y;
		Sidebar_SellButtonOffsetX = 0x34;
		Sidebar_TabButtonSpacing = 0x20;
		int cameos_y = Sidebar_TabButtonsY + 0x1e;
		Sidebar_CameoStripY = cameos_y;
		Sidebar_CameoColumnWidth = 0x40;
	}
}

#ifndef RA2_MODERN_BUILD
namespace Unsorted { extern bool ArmageddonMode; extern int CurrentFrame; }
#endif
extern HouseClass * ObserverHouse;
int Sidebar_RepairButtonX;
int Sidebar_TabButtonsX;
int Sidebar_CameoStripX;
int Sidebar_VisibleStripHeight;

inline HouseClass * Nth_Valid_House(int n)
{
	int found = 0;
	for (int index = 0; index < Houses.Count(); index++) {
		HouseClass * house = Houses[index];
		if (house && house->Class->IsMultiplayPassive != true && house != ObserverHouse && house->IsHuman) {
			if (found == n) {
				return(house);
			}
			found++;
		}
	}
	return(NULL);
}

inline int Kills_Of(HouseClass * house)
{
	if (house == NULL) {
		return(0);
	}
	int kills = 0;
	for (int j = 0; j < 20; j++) {
		kills += house->UnitsKilled[j];
	}
	for (int b = 0; b < 20; b++) {
		kills += house->BuildingsKilled[b];
	}
	return(kills);
}

inline int Owned_Of(HouseClass * house)
{
	if (house == NULL) {
		return(0);
	}
	return(house->CurAircraft + house->CurInfantry + house->CurBuildings + house->CurUnits);
}

inline int Money_Of(HouseClass * house)
{
	if (house == NULL) {
		return(0);
	}
	int money = house->Available_Money();
	if (money < 0) {
		money = 0;
	}
	return(money);
}

inline ColorScheme * Color_Of(HouseClass * house)
{
	if (house == NULL) {
		return(Fetch_Scheme_By_Name("Grey", 1));
	}
	if (house == ObserverHouse) {
		return(Fetch_Scheme_By_Name("LightGrey", 1));
	}
	if (house->IsDefeated) {
		return(Fetch_Scheme_By_Name("Grey", 1));
	}
	return(ColorSchemes[house->Scheme]);
}

Ladder * __fastcall Copy_Player_Ladder_Record(wchar_t const * name);

// FUNCTION: GAMEMD 0x006A5310
void SidebarClass::Init_IO(void)
{
	BASECLASS::Init_IO();
	SetControlSpacing();
	UpdateSidebarLayout(false);

#ifdef RA2_MODERN_BUILD
	if (!::Debug_Map) {
#else
	if (!Unsorted::ArmageddonMode) {
#endif
		Repair.IsSticky = 1;
		Repair.ID = 101;
		Repair.X = Sidebar_RepairButtonX;
		Repair.Y = Sidebar_RepairButtonY;
		Repair.DrawOffset.X = -480;
		Repair.DrawOffset.Y = 0;
		Repair.DrawOnSidebar = 1;
		Repair.ShapeDrawer = SidebarDrawer;
		Repair.IsOn = false;
		Repair.IsToggleType = 1;
		Repair.ReflectButtonState = 1;
		Repair.StopFlashing();

		Power.X = Sidebar_SellButtonOffsetX + Repair.X;
		Power.IsSticky = 1;
		Power.ID = 102;
		Power.Y = Repair.Y;
		Power.DrawOffset.X = -480;
		Power.DrawOffset.Y = 0;
		Power.DrawOnSidebar = 1;
		Power.ShapeDrawer = SidebarDrawer;
		Power.IsOn = false;
		Power.IsToggleType = 1;
		Power.ReflectButtonState = 1;
		Power.StopFlashing();

		for (int index = 0; index < STRIPS; index++) {
			TabButtons[index].IsSticky = 1;
			TabButtons[index].ID = 203 + index;
			TabButtons[index].X = Sidebar_TabButtonsX + Sidebar_TabButtonSpacing * index;
			TabButtons[index].Y = Sidebar_TabButtonsY;
			TabButtons[index].DrawOffset.X = -480;
			TabButtons[index].DrawOffset.Y = 0;
			TabButtons[index].DrawOnSidebar = 1;
			TabButtons[index].ShapeDrawer = SidebarDrawer;
			TabButtons[index].IsOn = false;
			TabButtons[index].IsToggleType = 2;
			TabButtons[index].ReflectButtonState = 1;
			TabButtons[index].Disable();
			TabButtons[index].StopFlashing();
		}

		Upgrade.IsSticky = 1;
		Upgrade.ID = 201;
		Upgrade.DrawOnSidebar = 1;
		Upgrade.ShapeDrawer = SidebarDrawer;
		Upgrade.Set_Flags(0x55);
		Upgrade.StopFlashing();

		Waypoint.IsSticky = 1;
		Waypoint.ID = 200;
		Waypoint.DrawOnSidebar = 1;
		Waypoint.ShapeDrawer = SidebarDrawer;
		Waypoint.Set_Flags(0x55);
		Waypoint.StopFlashing();

		for (int strip = 0; strip < STRIPS; strip++) {
			Column[strip].X = Sidebar_CameoStripX;
			Column[strip].Y = Sidebar_CameoStripY;
			Column[strip].ObjectRect = Rect(0, 0, 60, Sidebar_VisibleStripHeight);
			Column[strip].Init_IO(strip);
		}

		Reposition_Sidebar();
		UpdateSidebarLayout(true);

		if (IsSidebarActive) {
			Activate(false);
			Activate(true);
		}

		DiplomacyNumHouses = 0;
		if (Session.Type == GAME_IPX || Session.Type == GAME_INTERNET) {
			DiplomacyHouses[0] = Nth_Valid_House(0);

			while (DiplomacyNumHouses < 8 && DiplomacyHouses[DiplomacyNumHouses] != NULL) {
				HouseClass * house = DiplomacyHouses[DiplomacyNumHouses];

				DiplomacyKills[DiplomacyNumHouses] = Kills_Of(house);
				DiplomacyOwned[DiplomacyNumHouses] = Owned_Of(house);
				DiplomacyCredits[DiplomacyNumHouses] = Money_Of(house);
				DiplomacyColors[DiplomacyNumHouses] = Color_Of(house);

				DiplomacyRung[DiplomacyNumHouses] = 0;
				DiplomacyPoints[DiplomacyNumHouses] = 0;
				DiplomacyWins[DiplomacyNumHouses] = 0;
				DiplomacyLosses[DiplomacyNumHouses] = 0;
				DiplomacyDisconnects[DiplomacyNumHouses] = 0;
				DiplomacyWinStreak[DiplomacyNumHouses] = 0;

				if (Session.Type == GAME_INTERNET) {
					Ladder * stats = Copy_Player_Ladder_Record(house->UIName);
					if (stats) {
						DiplomacyRung[DiplomacyNumHouses] = stats->rung;
						DiplomacyPoints[DiplomacyNumHouses] = stats->points;
						DiplomacyWins[DiplomacyNumHouses] = stats->wins;
						DiplomacyLosses[DiplomacyNumHouses] = stats->losses;
						DiplomacyDisconnects[DiplomacyNumHouses] = stats->disconnects;
						DiplomacyWinStreak[DiplomacyNumHouses] = stats->win_streak;
						delete stats;
					}
				}

				DiplomacyNumHouses++;
#ifdef RA2_MODERN_BUILD
				if (DiplomacyNumHouses == ARRAY_SIZE(DiplomacyHouses)) break;
#endif
				DiplomacyHouses[DiplomacyNumHouses] = Nth_Valid_House(DiplomacyNumHouses);
			}
		}
		unknown_550C = 0;
	}
}

void * Sidebar_AlliedObserverLogoShape;
bool Sidebar_AlliedObserverLogoAllocated;
void * Sidebar_SovietObserverLogoShape;
bool Sidebar_SovietObserverLogoAllocated;
void * Sidebar_YuriObserverLogoShape;
bool Sidebar_YuriObserverLogoAllocated;
void * Sidebar_RandomFlagShape;
bool Sidebar_RandomFlagAllocated;
void * Sidebar_ObserverFlagShape;
bool Sidebar_ObserverFlagAllocated;
void * Sidebar_USAFlagShape;
bool Sidebar_USAFlagAllocated;
void * Sidebar_KoreanFlagShape;
bool Sidebar_KoreanFlagAllocated;
void * Sidebar_FrenchFlagShape;
bool Sidebar_FrenchFlagAllocated;
void * Sidebar_GermanFlagShape;
bool Sidebar_GermanFlagAllocated;
void * Sidebar_BritishFlagShape;
bool Sidebar_BritishFlagAllocated;
void * Sidebar_LibyanFlagShape;
bool Sidebar_LibyanFlagAllocated;
void * Sidebar_IraqiFlagShape;
bool Sidebar_IraqiFlagAllocated;
void * Sidebar_CubanFlagShape;
bool Sidebar_CubanFlagAllocated;
void * Sidebar_RussianFlagShape;
bool Sidebar_RussianFlagAllocated;
void * Sidebar_YuriFlagShape;
bool Sidebar_YuriFlagAllocated;
ShapeSet const * SidebarClass::SidebarShape;
ShapeSet const * SidebarClass::SidebarMiddleShape;
ShapeSet const * SidebarClass::SidebarBottomShape;
ShapeSet const * SidebarClass::SidebarAddonShape;
bool Sidebar_TopShapeAllocated;
bool Sidebar_MiddleShapeAllocated;
bool Sidebar_BottomShapeAllocated;
bool Sidebar_AddonShapeAllocated;
bool Sidebar_ClockShapeAllocated;
#ifndef RA2_MODERN_BUILD
extern ConvertClass * Sidebar_ObserverDrawer;
#endif

PaletteClass * __fastcall Get_Side_Button_Palette(void);
PaletteClass * __fastcall Get_Observer_Palette(void);

// FUNCTION: GAMEMD 0x006A5840
void SidebarClass::Init_For_House(void)
{
	BASECLASS::Init_For_House();

	PaletteClass palette = *Get_Side_Button_Palette();
	if (SidebarDrawer) {
		delete SidebarDrawer;
		SidebarDrawer = NULL;
	}
	SidebarDrawer = new ConvertClass(palette, palette, *VisibleSurface, 1, false);

	FileSystem::GCLOCK2_SHP = FileSystem::LoadWholeFileEx("GCLOCK2.SHP", Sidebar_ClockShapeAllocated);

	bool loaded = false;
	Power.Set_Shape((ShapeSet const *)FileSystem::LoadWholeFileEx("SELL.SHP", loaded), 0, 0);
	Power.SetLoadedStatus(loaded);
	Power.ShapeDrawer = SidebarDrawer;

	Repair.Set_Shape((ShapeSet const *)FileSystem::LoadWholeFileEx("REPAIR.SHP", loaded), 0, 0);
	Repair.SetLoadedStatus(loaded);
	Repair.ShapeDrawer = SidebarDrawer;

	for (int index = 0; index < STRIPS; index++) {
		char name[256];
		sprintf(name, "TAB%02d.SHP", index);
		TabButtons[index].Set_Shape((ShapeSet const *)FileSystem::LoadWholeFileEx(name, loaded), 0, 0);
		TabButtons[index].SetLoadedStatus(loaded);
		TabButtons[index].ShapeDrawer = SidebarDrawer;
	}

	Upgrade.Set_Shape((ShapeSet const *)FileSystem::LoadWholeFileEx("R-DN.SHP", loaded), 0, 0);
	Upgrade.SetLoadedStatus(loaded);
	Upgrade.ShapeDrawer = SidebarDrawer;

	Waypoint.Set_Shape((ShapeSet const *)FileSystem::LoadWholeFileEx("R-UP.SHP", loaded), 0, 0);
	Waypoint.SetLoadedStatus(loaded);
	Waypoint.ShapeDrawer = SidebarDrawer;

	SidebarShape = (ShapeSet const *)FileSystem::LoadWholeFileEx("SIDE1.SHP", Sidebar_TopShapeAllocated);
	SidebarMiddleShape = (ShapeSet const *)FileSystem::LoadWholeFileEx("SIDE2.SHP", Sidebar_MiddleShapeAllocated);
	SidebarBottomShape = (ShapeSet const *)FileSystem::LoadWholeFileEx("SIDE3.SHP", Sidebar_BottomShapeAllocated);
	SidebarAddonShape = (ShapeSet const *)FileSystem::LoadWholeFileEx("ADDON.SHP", Sidebar_AddonShapeAllocated);

	PaletteClass observer = *Get_Observer_Palette();
	if (Sidebar_ObserverDrawer) {
		delete Sidebar_ObserverDrawer;
		Sidebar_ObserverDrawer = NULL;
	}
	Sidebar_ObserverDrawer = new ConvertClass(observer, observer, *VisibleSurface, 1, false);

	Sidebar_AlliedObserverLogoShape = FileSystem::LoadWholeFileEx("OBSALLI.SHP", Sidebar_AlliedObserverLogoAllocated);
	Sidebar_SovietObserverLogoShape = FileSystem::LoadWholeFileEx("OBSSOVI.SHP", Sidebar_SovietObserverLogoAllocated);
	Sidebar_YuriObserverLogoShape = FileSystem::LoadWholeFileEx("OBSYURI.SHP", Sidebar_YuriObserverLogoAllocated);
	Sidebar_RandomFlagShape = FileSystem::LoadWholeFileEx("RANI.SHP", Sidebar_RandomFlagAllocated);
	Sidebar_ObserverFlagShape = FileSystem::LoadWholeFileEx("OBSI.SHP", Sidebar_ObserverFlagAllocated);
	Sidebar_USAFlagShape = FileSystem::LoadWholeFileEx("USAI.SHP", Sidebar_USAFlagAllocated);
	Sidebar_KoreanFlagShape = FileSystem::LoadWholeFileEx("JAPI.SHP", Sidebar_KoreanFlagAllocated);
	Sidebar_FrenchFlagShape = FileSystem::LoadWholeFileEx("FRAI.SHP", Sidebar_FrenchFlagAllocated);
	Sidebar_GermanFlagShape = FileSystem::LoadWholeFileEx("GERI.SHP", Sidebar_GermanFlagAllocated);
	Sidebar_BritishFlagShape = FileSystem::LoadWholeFileEx("GBRI.SHP", Sidebar_BritishFlagAllocated);
	Sidebar_LibyanFlagShape = FileSystem::LoadWholeFileEx("DJBI.SHP", Sidebar_LibyanFlagAllocated);
	Sidebar_IraqiFlagShape = FileSystem::LoadWholeFileEx("ARBI.SHP", Sidebar_IraqiFlagAllocated);
	Sidebar_CubanFlagShape = FileSystem::LoadWholeFileEx("LATI.SHP", Sidebar_CubanFlagAllocated);
	Sidebar_RussianFlagShape = FileSystem::LoadWholeFileEx("RUSI.SHP", Sidebar_RussianFlagAllocated);
	Sidebar_YuriFlagShape = FileSystem::LoadWholeFileEx("YRII.SHP", Sidebar_YuriFlagAllocated);
}

void * Sidebar_TabTransitionFirstShape;
#ifndef RA2_MODERN_BUILD
bool __fastcall GadgetClass_Is_Enabled(GadgetClass * gadget);
#endif

void * Sidebar_TabTransitionSecondShape;
void * Sidebar_TabTransitionThirdShape;
bool Sidebar_TabTransitionFirstShapeAllocated;
bool Sidebar_TabTransitionSecondShapeAllocated;
bool Sidebar_TabTransitionThirdShapeAllocated;

// FUNCTION: GAMEMD 0x006A5BF0
void SidebarClass::DisposeOfArt(void)
{
	BASECLASS::DisposeOfArt();

	if (Sidebar_TopShapeAllocated) { delete (void *)SidebarShape; Sidebar_TopShapeAllocated = false; }
	if (Sidebar_MiddleShapeAllocated) { delete (void *)SidebarMiddleShape; Sidebar_MiddleShapeAllocated = false; }
	if (Sidebar_BottomShapeAllocated) { delete (void *)SidebarBottomShape; Sidebar_BottomShapeAllocated = false; }
	if (Sidebar_AddonShapeAllocated) { delete (void *)SidebarAddonShape; Sidebar_AddonShapeAllocated = false; }
	if (Sidebar_TabTransitionFirstShapeAllocated) { delete Sidebar_TabTransitionFirstShape; Sidebar_TabTransitionFirstShapeAllocated = false; }
	if (Sidebar_TabTransitionSecondShapeAllocated) { delete Sidebar_TabTransitionSecondShape; Sidebar_TabTransitionSecondShapeAllocated = false; }
	if (Sidebar_TabTransitionThirdShapeAllocated) { delete Sidebar_TabTransitionThirdShape; Sidebar_TabTransitionThirdShapeAllocated = false; }
	if (Sidebar_ClockShapeAllocated) { delete FileSystem::GCLOCK2_SHP; Sidebar_ClockShapeAllocated = false; }
	if (Sidebar_AlliedObserverLogoAllocated) { delete Sidebar_AlliedObserverLogoShape; Sidebar_AlliedObserverLogoAllocated = false; }
	if (Sidebar_SovietObserverLogoAllocated) { delete Sidebar_SovietObserverLogoShape; Sidebar_SovietObserverLogoAllocated = false; }
	if (Sidebar_YuriObserverLogoAllocated) { delete Sidebar_YuriObserverLogoShape; Sidebar_YuriObserverLogoAllocated = false; }
	if (Sidebar_RandomFlagAllocated) { delete Sidebar_RandomFlagShape; Sidebar_RandomFlagAllocated = false; }
	if (Sidebar_USAFlagAllocated) { delete Sidebar_USAFlagShape; Sidebar_USAFlagAllocated = false; }
	if (Sidebar_KoreanFlagAllocated) { delete Sidebar_KoreanFlagShape; Sidebar_KoreanFlagAllocated = false; }
	if (Sidebar_FrenchFlagAllocated) { delete Sidebar_FrenchFlagShape; Sidebar_FrenchFlagAllocated = false; }
	if (Sidebar_GermanFlagAllocated) { delete Sidebar_GermanFlagShape; Sidebar_GermanFlagAllocated = false; }
	if (Sidebar_BritishFlagAllocated) { delete Sidebar_BritishFlagShape; Sidebar_BritishFlagAllocated = false; }
	if (Sidebar_LibyanFlagAllocated) { delete Sidebar_LibyanFlagShape; Sidebar_LibyanFlagAllocated = false; }
	if (Sidebar_IraqiFlagAllocated) { delete Sidebar_IraqiFlagShape; Sidebar_IraqiFlagAllocated = false; }
	if (Sidebar_CubanFlagAllocated) { delete Sidebar_CubanFlagShape; Sidebar_CubanFlagAllocated = false; }
	if (Sidebar_RussianFlagAllocated) { delete Sidebar_RussianFlagShape; Sidebar_RussianFlagAllocated = false; }
	if (Sidebar_ObserverFlagAllocated) { delete Sidebar_ObserverFlagShape; Sidebar_ObserverFlagAllocated = false; }
	if (Sidebar_YuriFlagAllocated) { delete Sidebar_YuriFlagShape; Sidebar_YuriFlagAllocated = false; }

	Power.ClearShape();
	Repair.ClearShape();
	for (int index = 0; index < STRIPS; index++) {
		TabButtons[index].ClearShape();
	}
	Upgrade.ClearShape();
	Waypoint.ClearShape();
}

// FUNCTION: GAMEMD 0x006A5ED0
void SidebarClass::FlagActiveStripForRedraw(void)
{
	IsToRedraw = true;
	Column[ActiveTabIndex].IsToRedraw = true;
	Map.Flag_To_Redraw();
#ifdef RA2_MODERN_BUILD
	if (unknown_53A0 <= ::Frame) {
		unknown_53A0 = ::Frame + 2;
#else
	if (unknown_53A0 <= Unsorted::CurrentFrame) {
		unknown_53A0 = Unsorted::CurrentFrame + 2;
#endif
	}
}

// FUNCTION: GAMEMD 0x006A5F20
void SidebarClass::OnTechnoDestroyed(TechnoClass * techno)
{
	if (IsSidebarActive && techno) {
		TechnoTypeClass const * type = techno->Techno_Type_Class();
		if (PlayerPtr) {
			RTTIType rtti = techno->Fetch_RTTI();
			int tab = GetObjectTabIdx(rtti, techno->Fetch_Heap_ID(), false);
			if (tab == ActiveTabIndex) {
				if (PlayerPtr->Has_Reached_Build_Limit(type)) {
					FlagActiveStripForRedraw();
				}
			} else if (rtti == RTTI_BUILDING) {
				if (((BuildingClass *)techno)->Class->IsHelipad && ActiveTabIndex == 3) {
					FlagActiveStripForRedraw();
				}
			}
		}
	}
}

// FUNCTION: GAMEMD 0x006A60A0
void SidebarClass::RepaintSidebar(int tab)
{
	if (tab == ActiveTabIndex) {
		IsToRedraw = true;
		Column[tab].IsToRedraw = true;
		Map.Flag_To_Redraw();
	}
}

// FUNCTION: GAMEMD 0x006A60E0
void SidebarClass::FlagStripForRedrawIfActive(int tab)
{
	if (tab == ActiveTabIndex) {
		FlagActiveStripForRedraw();
	}
}


// FUNCTION: GAMEMD 0x006A6140
bool SidebarClass::Factory_Link(FactoryClass * factory, RTTIType type, int id)
{
	return Column[GetObjectTabIdx(type, id, false)].Factory_Link(factory, type, id);
}

// FUNCTION: GAMEMD 0x006A6220
bool SidebarClass::SetSellButtonActive(int control)
{
	bool old = IsSellButtonActive;
	if (control == -1) {
		control = IsSellButtonActive ? 0 : 1;
	}
	switch (control) {
		case 1:
			IsSellButtonActive = true;
			break;

		default:
		case 0:
			IsSellButtonActive = false;
			break;
	}
	if (old != IsSellButtonActive) {
		Flag_To_Redraw();
		IsToRedraw = true;
		if (!IsSellButtonActive) {
			Set_Default_Mouse(MOUSE_NORMAL, false);
		}
	}
	return old;
}

// FUNCTION: GAMEMD 0x006A6290
bool SidebarClass::SetRepairButtonActive(int control)
{
	bool old = IsRepairActive;
	if (control == -1) {
		control = IsRepairActive ? 0 : 1;
	}
	switch (control) {
		case 1:
			IsRepairActive = true;
			break;

		default:
		case 0:
			IsRepairActive = false;
			break;
	}
	if (old != IsRepairActive) {
		Flag_To_Redraw();
		IsToRedraw = true;
		if (!IsRepairActive) {
			Set_Default_Mouse(MOUSE_NORMAL, false);
		}
	}
	return old;
}

// FUNCTION: GAMEMD 0x006A6300
bool SidebarClass::Add(RTTIType type, int id)
{
#ifdef RA2_MODERN_BUILD
	if (!::Debug_Map) {
#else
	if (!Unsorted::ArmageddonMode) {
#endif
		int previous = FindFirstNonemptyTab();
		int tab = GetObjectTabIdx(type, id, false);
		if (Column[tab].Add(type, id)) {
			EnableTab(tab);
			Activate(true);

			if (previous == -1) {
				SetTab(FindFirstNonemptyTab());
			}

			IsToRedraw = true;
			Flag_To_Redraw();
			if (tab == ActiveTabIndex) {
				IsToBlitSidebar = true;
			}
			return true;
		}
	}
	return false;
}

// FUNCTION: GAMEMD 0x006A6610
void SidebarClass::UpdateScrollButtons(void)
{
	if (PlayerPtr != ObserverHouse) {
		int visible = GetVisibleCameoCount();
		if (Column[ActiveTabIndex].BuildableCount > visible) {
#ifdef RA2_MODERN_BUILD
			if (!Upgrade.Is_Enabled()) {
#else
			if (!GadgetClass_Is_Enabled(&Upgrade)) {
#endif
				Upgrade.Enable();
			}
#ifdef RA2_MODERN_BUILD
			if (!Waypoint.Is_Enabled()) {
#else
			if (!GadgetClass_Is_Enabled(&Waypoint)) {
#endif
				Waypoint.Enable();
			}
		} else {
#ifdef RA2_MODERN_BUILD
			if (Upgrade.Is_Enabled()) {
#else
			if (GadgetClass_Is_Enabled(&Upgrade)) {
#endif
				Upgrade.Disable();
			}
#ifdef RA2_MODERN_BUILD
			if (Waypoint.Is_Enabled()) {
#else
			if (GadgetClass_Is_Enabled(&Waypoint)) {
#endif
				Waypoint.Disable();
			}
		}
	} else {
		int visible = GetVisibleCameoCount();
		if (DiplomacyNumHouses * 4 > visible) {
#ifdef RA2_MODERN_BUILD
			if (!Upgrade.Is_Enabled()) {
#else
			if (!GadgetClass_Is_Enabled(&Upgrade)) {
#endif
				Upgrade.Enable();
			}
#ifdef RA2_MODERN_BUILD
			if (!Waypoint.Is_Enabled()) {
#else
			if (!GadgetClass_Is_Enabled(&Waypoint)) {
#endif
				Waypoint.Enable();
			}
		} else {
#ifdef RA2_MODERN_BUILD
			if (Upgrade.Is_Enabled()) {
#else
			if (GadgetClass_Is_Enabled(&Upgrade)) {
#endif
				Upgrade.Disable();
			}
#ifdef RA2_MODERN_BUILD
			if (Waypoint.Is_Enabled()) {
#else
			if (GadgetClass_Is_Enabled(&Waypoint)) {
#endif
				Waypoint.Disable();
			}
		}
	}
}

// FUNCTION: GAMEMD 0x006A67A0
void SidebarClass::EnableTab(int tab)
{
	if (FindFirstNonemptyTab() == -1 && Sidebar_TabTransitionFirstShape) {
		unknown_5398 = 1;
		unknown_5394 = 0;
	}
#ifdef RA2_MODERN_BUILD
	if (!TabButtons[tab].Is_Enabled()) {
#else
	if (!GadgetClass_Is_Enabled(&TabButtons[tab])) {
#endif
		TabButtons[tab].Enable();
	}
	if (tab == ActiveTabIndex) {
		UpdateScrollButtons();
	}
}

// FUNCTION: GAMEMD 0x006A6820
void SidebarClass::DisableTabIfEmpty(int tab)
{
	if (Column[tab].BuildableCount > 0) {
		UpdateScrollButtons();
		return;
	}
	TabButtons[tab].Disable();

	int first = FindFirstNonemptyTab();
	if (first == -1) {
		UpdateScrollButtons();
		if (Sidebar_TabTransitionFirstShape) {
			unknown_5398 = -1;
			unknown_5394 = ((short *)Sidebar_TabTransitionFirstShape)[3];
		}
	} else {
		SetTab(first);
	}
}

static inline int Max_Visible_Cameos(void)
{
#ifdef RA2_MODERN_BUILD
	int const reserved = Scen->PlayerSideIndex == 0 ? 26 : 18;
	int const rows = (SidebarRect.Y - Sidebar_CameoStripY - reserved + SidebarRect.Height - 7) / 50;
	// Scrolling draws one extra row from the same tab's button array.
	constexpr int max_rows = SidebarClass::StripClass::SELECT_BUTTONS / SidebarClass::STRIPS / SidebarClass::COLUMNS - 1;
	return max(0, min(rows, max_rows));
#else
	int side = Scen->PlayerSideIndex;
	int reserved;
	if (side == 0) {
		reserved = 0x1a;
	} else if (side == 1) {
		reserved = 0x12;
	} else {
		reserved = 0x12;
	}
	return (SidebarRect.Y - Sidebar_CameoStripY - reserved + SidebarRect.Height - 7) / 50;
#endif
}

extern CCToolTip * ToolTips;

// FUNCTION: GAMEMD 0x006A6C30
void SidebarClass::Draw_It(bool complete)
{
	LastDrawRect = RECT_NONE;

#ifdef RA2_MODERN_BUILD
	Surface * old = LogicalSurface;
	LogicalSurface = SidebarSurface;
#else
	Surface * old = DSurface::Temp;
	DSurface::Temp = SidebarSurface;
#endif
	bool redrawn = false;

	Rect window(0, 0, SidebarSurface->Get_Width(), SidebarSurface->Get_Height());

	complete = complete || IsToRedraw || IsForceCompleteRedraw;

#ifdef RA2_MODERN_BUILD
	if (IsSidebarActive && complete && !::Debug_Map) {
#else
	if (IsSidebarActive && complete && !Unsorted::ArmageddonMode) {
#endif
		if (IsForceCompleteRedraw) {
			redrawn = true;

			Draw_Shape(*SidebarSurface, *SidebarDrawer, SidebarShape, 0, Point2D(0, SidebarRect.Y), window, SHAPE_WIN_REL);

			int y = Sidebar_CameoStripY;
			for (int i = 0; i < Max_Visible_Cameos(); i++) {
				Draw_Shape(*SidebarSurface, *SidebarDrawer, SidebarMiddleShape, 0, Point2D(0, y), window, SHAPE_WIN_REL);
				y += SidebarMiddleShape->Get_Height();
			}

			Draw_Shape(*SidebarSurface, *SidebarDrawer, SidebarBottomShape, 0, Point2D(0, y), window, SHAPE_WIN_REL);
			Draw_Shape(*SidebarSurface, *SidebarDrawer, SidebarAddonShape, 0, Point2D(0, y + SidebarBottomShape->Get_Height()), window, SHAPE_WIN_REL);
		}

		Power.Draw_Me(redrawn);
		Repair.Draw_Me(redrawn);
		for (int index = 0; index < STRIPS; index++) {
			TabButtons[index].Draw_Me(true);
		}
		Upgrade.Draw_Me(redrawn);
		Waypoint.Draw_Me(redrawn);

		if (unknown_5398 != 0) {
			Draw_Shape(*SidebarSurface, *SidebarDrawer, (ShapeSet const *)Sidebar_TabTransitionFirstShape, unknown_5394, Point2D(0, Sidebar_CameoStripY), window, SHAPE_WIN_REL);
			Draw_Shape(*SidebarSurface, *SidebarDrawer, (ShapeSet const *)Sidebar_TabTransitionSecondShape, unknown_5394, Point2D(0, Sidebar_CameoStripY), window, SHAPE_WIN_REL);
			Draw_Shape(*SidebarSurface, *SidebarDrawer, (ShapeSet const *)Sidebar_TabTransitionThirdShape, unknown_5394, Point2D(0, Sidebar_CameoStripY), window, SHAPE_WIN_REL);
		}
		IsToBlitSidebar = true;
	}

	Column[ActiveTabIndex].Draw_It(IsForceCompleteRedraw);
	BASECLASS::Draw_It(complete || redrawn);

	if (Power.IsDrawn) {
		Power.IsDrawn = false;
		IsToBlitSidebar = true;
	}
	if (Repair.IsDrawn) {
		Repair.IsDrawn = false;
		IsToBlitSidebar = true;
	}
	for (int index = 0; index < STRIPS; index++) {
		if (TabButtons[index].IsDrawn) {
			IsToBlitSidebar = true;
			TabButtons[index].IsDrawn = false;
		}
	}
	if (Upgrade.IsDrawn) {
		Upgrade.IsDrawn = false;
		IsToBlitSidebar = true;
	}
	if (Waypoint.IsDrawn) {
		Waypoint.IsDrawn = false;
		IsToBlitSidebar = true;
	}
	if (ToolTips != NULL) {
		ToolTips->Draw_Current(true);
	}

	Blit_Sidebar(IsToBlitSidebar || IsForceCompleteRedraw);
	IsToRedraw = false;
	IsForceCompleteRedraw = false;
#ifdef RA2_MODERN_BUILD
	LogicalSurface = (DSurface *)old;
#else
	DSurface::Temp = (DSurface *)old;
#endif
}

#ifdef RA2_MODERN_BUILD
extern class SHPStruct * Tab_CreditsShape;
#else
namespace Unsorted { extern bool ScenarioStarted; }
#endif
bool SidebarClass::IsToBlitSidebar;
bool SidebarClass::IsToEraseSidebarMouse;

// FUNCTION: GAMEMD 0x006A70E0
void SidebarClass::Blit_Sidebar(bool complete)
{
#ifdef RA2_MODERN_BUILD
	if (IsSidebarActive && GameActive && ::ScenarioActive) {
		static bool screen_was_shaking = false;
		bool const screen_shaking = (ScreenX != 0 || ScreenY != 0);
		bool const restore_after_shake = screen_shaking || screen_was_shaking;
		screen_was_shaking = screen_shaking;

		int const left = Options.IsSidebarOnRight ? TacticalRect.Width : 0;
		auto blit = [left](Rect const &src) {
			Rect dest = src;
			dest.X += left;
			VisibleSurface->Blit_From(VisibleSurface->Get_Rect(), dest, *SidebarSurface,
				SidebarSurface->Get_Rect(), src, false, true);
		};

		if (complete || IsToBlitSidebar || restore_after_shake) {
			blit(SidebarSurface->Get_Rect());
			IsToRedrawCredits = false;
		} else {
			if (IsToRedrawCredits) {
				int const credits_w = SidebarRect.Width > 0 ? SidebarRect.Width : SidebarSurface->Get_Width();
				int const shape_h = Tab_CreditsShape ? reinterpret_cast<ShapeSet const *>(Tab_CreditsShape)->Get_Height() : 0;
				int const font_h = (BitFont::Instance && BitFont::Instance->InternalPTR) ?
					BitFont::Instance->InternalPTR->FontHeight + 4 : 0;
				int const credits_h = min(SidebarSurface->Get_Height(), max(max(20, shape_h + 4), font_h));
				if (credits_w > 0 && credits_h > 0) {
					blit(Rect(0, 0, credits_w, credits_h));
				}
				IsToRedrawCredits = false;
			}
			if (LastDrawRect != RECT_NONE && LastDrawRect.Is_Valid()) {
				blit(LastDrawRect);
			}
		}
	}
	IsToBlitSidebar = false;
#else
	if (IsSidebarActive && GameActive && Unsorted::ScenarioStarted) {

		RECT crect;
		GetClientRect(MainWindow, &crect);

		POINT scrnpt;
		scrnpt.x = crect.left;
		scrnpt.y = crect.top;
		ClientToScreen(MainWindow, &scrnpt);

		if (!IsToBlitSidebar && !complete) {
			IsToBlitSidebar = false;
			if (LastDrawRect == RECT_NONE) {
				if (IsToRedrawCredits) {
					MouseCursor->Draw_Mouse(SidebarSurface, true);
					VisibleSurface->Blit_From(
						Rect(scrnpt.x + (Options.IsSidebarOnRight ? DSurface::ViewBounds.Width : 0), scrnpt.y, SidebarRect.Width, 16),
						*SidebarSurface,
						Rect(0, 0, SidebarRect.Width, 16),
						false,
						true
					);
					IsToRedrawCredits = false;
					IsToEraseSidebarMouse = true;
				}
				IsToBlitSidebar = false;
				return;
			}
		} else {
			IsToBlitSidebar = true;
		}

		MouseCursor->Draw_Mouse(SidebarSurface, true);
		if (LastDrawRect == RECT_NONE && !complete) {
			if (IsToRedrawCredits) {
				VisibleSurface->Blit_From(Rect(scrnpt.x + (Options.IsSidebarOnRight ? DSurface::ViewBounds.Width : 0), scrnpt.y, SidebarRect.Width, 16), *SidebarSurface, Rect(0, 0, SidebarRect.Width, 16), false, true);
				IsToRedrawCredits = false;
			}
			VisibleSurface->Blit_From(Rect(scrnpt.x + (Options.IsSidebarOnRight ? DSurface::ViewBounds.Width : 0), scrnpt.y + SidebarRect.Y, SidebarRect.Width, SidebarSurface->Get_Height() - SidebarRect.Y), *SidebarSurface, Rect(0, SidebarRect.Y, SidebarRect.Width, SidebarRect.Height), false, true);
		} else if (IsToBlitSidebar) {
			Rect sb_rect = SidebarSurface->Get_Rect();
			VisibleSurface->Blit_From(Rect(scrnpt.x + (Options.IsSidebarOnRight ? DSurface::ViewBounds.Width : 0), scrnpt.y, sb_rect.Width, sb_rect.Height), *SidebarSurface, Rect(0, 0, sb_rect.Width, sb_rect.Height), false, true);
		} else {
			VisibleSurface->Blit_From(Rect(scrnpt.x + LastDrawRect.X + (Options.IsSidebarOnRight ? DSurface::ViewBounds.Width : 0), scrnpt.y + LastDrawRect.Y, LastDrawRect.Width, LastDrawRect.Height), *SidebarSurface, LastDrawRect, false, true);
		}
		IsToEraseSidebarMouse = true;
	}
	IsToBlitSidebar = false;
#endif
}

// FUNCTION: GAMEMD 0x006A74A0
void SidebarClass::ActivateTabButtons(int tab)
{
	ActiveTabIndex = tab;
	TabButtons[tab].Turn_On();
	StripClass & current = Column[ActiveTabIndex];
	current.AllowedToDraw = true;
	int count = Max_Visible() * 2;
	for (int added = 0; added < count; added++) {
		StripClass::SelectButton[current.ID * 60 + added].Zap();
		Map.Add_A_Button(StripClass::SelectButton[current.ID * 60 + added]);
	}
	Map.IsForceCompleteRedraw = true;
	UpdateScrollButtons();
}

// FUNCTION: GAMEMD 0x006A7590
void SidebarClass::SetTab(int tab)
{
	if (tab != ActiveTabIndex) {
		TabButtons[ActiveTabIndex].Turn_Off();
		Column[ActiveTabIndex].RemoveButtons();
		ActiveTabIndex = tab;
		TabButtons[tab].Turn_On();
		Column[ActiveTabIndex].AddButtons();
		UpdateScrollButtons();
		IsForceCompleteRedraw = true;
	}
}

// FUNCTION: GAMEMD 0x006A76F0
void SidebarClass::Start_Tab_Flash(int tab)
{
#ifdef RA2_MODERN_BUILD
	int delay = 10 - ::Frame % 10;
	TabButtons[tab].StartFlashing(10, delay, (::Frame + delay) / 10 % 2 == 0);
#else
	int delay = 10 - Unsorted::CurrentFrame % 10;
	TabButtons[tab].StartFlashing(10, delay, (Unsorted::CurrentFrame + delay) / 10 % 2 == 0);
#endif
	Map.IsForceCompleteRedraw = true;
	Map.Flag_To_Redraw();
}

// FUNCTION: GAMEMD 0x006A7760
void SidebarClass::Stop_Tab_Flash(int tab)
{
	TabButtons[tab].StopFlashing();
}

// FUNCTION: GAMEMD 0x006A7780
void SidebarClass::AI(KeyNumType & input, Point2D const & xy)
{
	Point2D const sidebar_origin(SidebarRect.X, SidebarRect.Y);
	Point2D relative = xy - Point2D(sidebar_origin.X, 0);
#ifdef RA2_MODERN_BUILD
	if (!::Debug_Map) {
#else
	if (!Unsorted::ArmageddonMode) {
#endif
		Activate(1);
		for (int index = 0; index < STRIPS; index++) {
			Column[index].AI(input, relative);
		}
	}
	if (IsSidebarActive) {
		if (unknown_5398 == 1) {
			int frame = ++unknown_5394;
			if (frame > ((ShapeSet const *)Sidebar_TabTransitionFirstShape)->Get_Count()) {
				unknown_5398 = 0;
				unknown_5394 = 0;
			}
		} else if (unknown_5398 == -1) {
			int frame = --unknown_5394;
			if (frame < 0) {
				unknown_5398 = 0;
				unknown_5394 = 0;
			}
		}
		SetRepairButtonActive(PlayerPtr->CurBuildings > 0);
		if (input == (102 | KN_BUTTON)) {
			VocClass::PlayGlobal(Rule->GUIMainButtonSound, 1.0f, 0x2000, NULL);
			Sell_Mode_Control(-1);
		} else if (input == (101 | KN_BUTTON)) {
			VocClass::PlayGlobal(Rule->GUIMainButtonSound, 1.0f, 0x2000, NULL);
			Repair_Mode_Control(-1);
		} else if (input < (203 | KN_BUTTON) || input >= (207 | KN_BUTTON)) {
			int key = input & ~KN_UNK;
			if (key == (Upgrade.ID | KN_BUTTON)) {
				Upgrade.IsPressed = false;
				bool paged = Column[ActiveTabIndex].Page(false);
				if (!paged) {
					VocClass::PlayGlobal(Rule->ScoldSound, 1.0f, 0x2000, NULL);
				} else {
					VocClass::PlayGlobal(Rule->GUITabSound, 1.0f, 0x2000, NULL);
				}
			} else if (key == (Waypoint.ID | KN_BUTTON)) {
				Waypoint.IsPressed = false;
				bool paged = Column[ActiveTabIndex].Page(true);
				if (!paged) {
					VocClass::PlayGlobal(Rule->ScoldSound, 1.0f, 0x2000, NULL);
				} else {
					VocClass::PlayGlobal(Rule->GUITabSound, 1.0f, 0x2000, NULL);
				}
			}
		} else {
			SetTab(input - (203 | KN_BUTTON));
			VocClass::PlayGlobal(Rule->GUITabSound, 1.0f, 0x2000, NULL);
		}
		bool redraw = false;
		for (int index = 0; index < STRIPS; index++) {
			if (TabButtons[index].AI()) redraw = true;
		}
		if (redraw) {
			IsToRedraw = true;
			IsToBlitSidebar = true;
			Map.IsForceCompleteRedraw = true;
			Flag_To_Redraw();
		}
	}
	if (!IsSellMode && Power.IsOn) Power.Turn_Off();
	if (!IsRepairMode && Repair.IsOn) Repair.Turn_Off();
	BASECLASS::AI(input, xy);
}

// FUNCTION: GAMEMD 0x006A7D20
void SidebarClass::Recalc(void)
{
	bool redraw = false;
	for (int index = 0; index < STRIPS; index++) {
		if (Column[index].Recalc() && index == ActiveTabIndex) {
			Column[index].IsToRedraw = true;
			redraw = true;
		}
	}
	if (redraw) {
		IsToRedraw = true;
		Flag_To_Redraw();
	}
}

void Stop_Ingame_Movie(void);

// FUNCTION: GAMEMD 0x006A7D70
bool SidebarClass::Activate(int control)
{
	bool old = IsSidebarActive;

	if (Session.Play && Session.Type != GAME_NORMAL && Session.Type != GAME_SKIRMISH) {
		return(old);
	}

	switch (control) {
		case -1:
			IsSidebarActive = IsSidebarActive == false;
			break;

		case 1:
			IsSidebarActive = true;
			break;

		default:
		case 0:
			IsSidebarActive = false;
			break;
	}

	bool changed = IsSidebarActive != old;
	if (changed) {
		Set_Buttons(IsSidebarActive);
		if (IsSidebarActive) {
			Reposition_Sidebar();
			IsToRedraw = true;
			Power.Zap();
			Add_A_Button(Power);
			Repair.Zap();
			Add_A_Button(Repair);
			for (int index = 0; index < STRIPS; index++) {
				TabButtons[index].Zap();
				TabButtons[index].IsPressed = false;
				Add_A_Button(TabButtons[index]);
			}
			Upgrade.Zap();
			Map.Add_A_Button(Upgrade);
			Waypoint.Zap();
			Map.Add_A_Button(Waypoint);
			Background.Zap();
			Add_A_Button(Background);
			RadarButton.Zap();
			Add_A_Button(RadarButton);
			for (int strip = 0; strip < STRIPS; strip++) {
				Column[strip].TopIndex = 0;
				if (Column[strip].BuildableCount > 0) {
					TabButtons[strip].Enable();
				}
			}
			TabButtons[ActiveTabIndex].Turn_On();
			StripClass & current = Column[ActiveTabIndex];
			current.AllowedToDraw = true;
			int count = Max_Visible() * 2;
			for (int added = 0; added < count; added++) {
				StripClass::SelectButton[current.ID * 60 + added].Zap();
				Map.Add_A_Button(StripClass::SelectButton[current.ID * 60 + added]);
			}
			Map.IsForceCompleteRedraw = true;
			UpdateScrollButtons();
		} else {
			Stop_Ingame_Movie();
			Remove_A_Button(Power);
			Remove_A_Button(Repair);
			Remove_A_Button(Background);
			for (int index = 0; index < STRIPS; index++) {
				Remove_A_Button(TabButtons[index]);
			}
			Remove_A_Button(Upgrade);
			Remove_A_Button(Waypoint);
			StripClass & current = Column[ActiveTabIndex];
			for (int slot = 0; slot < 60; slot++) {
				Map.Remove_A_Button(StripClass::SelectButton[current.ID * 60 + slot]);
			}
			Remove_A_Button(RadarButton);
		}
		Flag_To_Redraw(GS_REDRAW_ALL);
	}
	return(changed);
}

// FUNCTION: GAMEMD 0x006A8080
int SidebarClass::Cameos_Width(int count)
{
	return Sidebar_CameoColumnWidth * count;
}

// FUNCTION: GAMEMD 0x006A8090
int SidebarClass::Cameos_Height(int count)
{
	return Sidebar_CameoRowHeight * count + 1;
}

// FUNCTION: GAMEMD 0x006A80A0
SidebarClass::StripClass::StripClass(InitClass const &) :
	X(0),
	Y(0),
	ObjectRect(RECT_NONE),
	ID(0),
	IsToRedraw(true),
	IsBuilding(false),
	IsScrollingDown(false),
	IsScrolling(false),
	Flasher(-1),
	TopIndex(0),
	Scroller(0),
	Slid(0),
	LastSlid(0),
	BuildableCount(0)
{
	for (int index = 0; index < MAX_BUILDABLES; index++) {
		Buildables[index].BuildableID = 0;
		Buildables[index].BuildableType = RTTI_NONE;
		Buildables[index].IsAlt = 0;
		Buildables[index].Factory = NULL;
	}
}

// FUNCTION: GAMEMD 0x006A8160
void SidebarClass::StripClass::One_Time(int)
{
	FileSystem::DARKEN_SHP = FileSystem::LoadFile("DARKEN.SHP", false);
}

// FUNCTION: GAMEMD 0x006A8180
ShapeSet const * SidebarClass::StripClass::Get_Special_Cameo(SuperWeaponType type)
{
	if ((unsigned)type < (unsigned)SuperWeaponTypes.Count()) {
		return SuperWeaponTypes[type]->CameoData;
	}
	return NULL;
}

// FUNCTION: GAMEMD 0x006A81B0
void SidebarClass::StripClass::Init_Clear(void)
{
	IsScrollingDown = false;
	IsScrolling = false;
	IsBuilding = false;
	Flasher = -1;
	TopIndex = 0;
	Slid = 0;
	BuildableCount = 0;

	for (int index = 0; index < MAX_BUILDABLES; index++) {
		Buildables[index].BuildableID = 0;
		Buildables[index].BuildableType = RTTI_NONE;
		Buildables[index].IsAlt = 0;
		Buildables[index].Factory = NULL;
		Buildables[index].unknown_10 = 0;
		Buildables[index].Progress.Set_Rate(0);
		Buildables[index].Progress.Set_Stage(0);
		Buildables[index].FlashEndFrame = 0;
	}
}

// FUNCTION: GAMEMD 0x006A8220
void SidebarClass::StripClass::Init_IO(int id)
{
	ID = id;

	int rows = Map.Max_Visible();
	for (int row = 0; row < rows; row++) {
		for (int col = 0; col < 2; col++) {
			int slot = row * 2 + col;
			SelectClass & g = SelectButton[ID * 60 + slot];
			g.ID = 202;
			g.X = Map.Column[ID].X + Sidebar_CameoColumnWidth * col;
			g.Y = Map.Column[ID].Y + Cameos_Height(row);
			g.Width = 60;
			g.Height = 48;
			g.Set_Owner(*this, slot);
		}
	}
}

// FUNCTION: GAMEMD 0x006A8330
void SidebarClass::StripClass::Activate(void)
{
	int count = Map.GetVisibleCameoCount();
	for (int index = 0; index < count; index++) {
		SelectButton[ID * 60 + index].Zap();
		Map.Add_A_Button(SelectButton[ID * 60 + index]);
	}
	Map.IsForceCompleteRedraw = true;
}

// FUNCTION: GAMEMD 0x006A83E0
void SidebarClass::StripClass::Deactivate(void)
{
	for (int index = 0; index < 60; index++) {
		Map.Remove_A_Button(SelectButton[ID * 60 + index]);
	}
}

TechnoTypeClass const * __fastcall Fetch_Techno_Type(RTTIType type, int id);

// FUNCTION: GAMEMD 0x006A8420
bool SidebarClass::StripClass::SortsBefore(RTTIType type, int id, RTTIType otherType, int otherId)
{
	TechnoTypeClass const * left = Fetch_Techno_Type(type, id);
	TechnoTypeClass const * right = Fetch_Techno_Type(otherType, otherId);

	if (otherType == RTTI_NONE) {
		return true;
	}

	bool leftSpecial = (type == RTTI_SPECIAL || type == RTTI_SUPERWEAPON || type == RTTI_SUPERWEAPONTYPE);
	bool rightSpecial = (otherType == RTTI_SPECIAL || otherType == RTTI_SUPERWEAPON || otherType == RTTI_SUPERWEAPONTYPE);
	bool leftTech, leftAir, leftNaval, leftNormal, rightTech, rightAir, rightNaval, rightNormal;
	int leftCost, rightCost;
	wchar_t const * leftName;
	wchar_t const * rightName;

	if (leftSpecial && rightSpecial) {
		SuperWeaponTypeClass * a = SuperWeaponTypes[id];
		SuperWeaponTypeClass * b = SuperWeaponTypes[otherId];
		if (a->RechargeTime < b->RechargeTime) {
			return true;
		}
		if (a->RechargeTime > b->RechargeTime) {
			return false;
		}
		leftName = a->UIName;
		rightName = b->UIName;
		goto compare_names;
	}

	if (!leftSpecial && !rightSpecial) {
		int side = PlayerPtr->Class->Side;
		bool leftOwn = (side == left->AIBasePlanningSide);
		bool rightOwn = (side == right->AIBasePlanningSide);
		if (leftOwn && !rightOwn) {
			return true;
		}
		if (!leftOwn && rightOwn) {
			return false;
		}
	}

	leftTech = (type == RTTI_UNITTYPE || type == RTTI_AIRCRAFTTYPE);
	leftAir = leftTech && left->ConsideredAircraft;
	leftNaval = leftTech && left->Naval;
	leftNormal = !leftAir && !leftNaval;

	rightTech = (otherType == RTTI_UNITTYPE || otherType == RTTI_AIRCRAFTTYPE);
	rightAir = rightTech && right->ConsideredAircraft;
	rightNaval = rightTech && right->Naval;
	rightNormal = !rightAir && !rightNaval;

	if (leftSpecial) {
		if (rightAir || rightNaval || rightNormal) {
			return true;
		}
	} else if (leftNormal) {
		if (rightSpecial) {
			return false;
		}
		if (rightAir || rightNaval) {
			return true;
		}
	} else if (leftAir) {
		if (rightSpecial) {
			return false;
		}
		if (rightNormal) {
			return false;
		}
		if (rightNaval) {
			return true;
		}
	} else if (leftNaval) {
		if (rightSpecial) {
			return false;
		}
		if (rightNormal || rightAir) {
			return false;
		}
	}

	if (left->Level < right->Level) {
		return true;
	}
	if (left->Level > right->Level) {
		return false;
	}
	leftCost = left->Cost_Of(PlayerPtr);
	rightCost = right->Cost_Of(PlayerPtr);
	if (leftCost < rightCost) {
		return true;
	}
	if (leftCost > rightCost) {
		return false;
	}
	leftName = left->UIName;
	rightName = right->UIName;
compare_names:
	if (wcscmp(leftName, rightName) > 0) {
		return false;
	}
	return true;
}

// FUNCTION: GAMEMD 0x006A87F0
bool SidebarClass::StripClass::Add(RTTIType type, int id)
{
#ifdef RA2_MODERN_BUILD
	if (BuildableCount < MAX_BUILDABLES) {
#else
	if (BuildableCount <= MAX_BUILDABLES) {
#endif
		for (int index = 0; index < BuildableCount; index++) {
			if (Buildables[index].BuildableType == type && Buildables[index].BuildableID == id) {
				return false;
			}
		}
		if (!ScenarioInit && type != RTTI_SPECIAL) {
			VoxClass::Play("EVA_NewConstructionOptions");
		}
		InsertBuildableInOrder(type, id);
		IsToRedraw = true;
		Map.IsForceCompleteRedraw = true;
		return true;
	}
	return false;
}

// FUNCTION: GAMEMD 0x006A8860
bool SidebarClass::StripClass::Scroll(bool up, int amount)
{
	if (up) {
		if (!TopIndex) {
			return false;
		}
		Scroller -= amount;
	} else {
		int rows = Map.Max_Visible();
		if (PlayerPtr == ObserverHouse) {
			if (TopIndex + rows / 2 >= Map.DiplomacyNumHouses) {
				return false;
			}
		} else if ((TopIndex + rows) * 2 >= BuildableCount) {
			return false;
		}
		Scroller += amount;
	}
	return true;
}

// FUNCTION: GAMEMD 0x006A8920
bool SidebarClass::StripClass::Scroll(bool up)
{
	return Scroll(up, 1);
}

// FUNCTION: GAMEMD 0x006A89E0
bool SidebarClass::StripClass::Page(bool up)
{
	int amount = Map.Max_Visible();
	if (PlayerPtr == ObserverHouse) {
		amount = 1;
	}
	return Scroll(up, amount);
}

// FUNCTION: GAMEMD 0x006A8B10
void SidebarClass::StripClass::Flag_To_Redraw(void)
{
	IsToRedraw = true;
	Map.Flag_To_Redraw();
}

wchar_t Sidebar_TooltipBuffer[66];

int Sidebar_ScrollRate;
void __fastcall SetSidebarTabBuilding(BuildingClass * building);

// FUNCTION: GAMEMD 0x006A8B30
bool SidebarClass::StripClass::AI(KeyNumType & input, Point2D const & xy)
{
	bool redraw = false;
	if (!IsScrolling && Scroller) {
		int rows = Map.Max_Visible();
		int count = BuildableCount;
		int columns = 2;
		int visible = rows * 2;
		if (PlayerPtr == ObserverHouse) {
			count = Map.DiplomacyNumHouses;
			rows /= 2;
			columns = 1;
			visible = rows;
		}
		if (count <= visible) {
			Scroller = 0;
		} else if (Scroller < 0) {
			if (!TopIndex) {
				Scroller = 0;
			} else {
				Scroller++;
				IsScrollingDown = false;
				IsScrolling = true;
				TopIndex--;
				Slid = 0;
			}
		} else if ((TopIndex + rows) * columns >= count) {
			Scroller = 0;
		} else {
			Scroller--;
			Slid = Sidebar_CameoRowHeight;
			IsScrollingDown = true;
			IsScrolling = true;
		}
	}
	if (IsScrolling) {
		if (IsScrollingDown) {
			Slid -= Sidebar_ScrollRate;
			if (Slid <= 0) {
				IsScrolling = false;
				Slid = 0;
				TopIndex++;
			}
		} else {
			Slid += Sidebar_ScrollRate;
			if (Slid >= Sidebar_CameoRowHeight) {
				IsScrolling = false;
				Slid = 0;
			}
		}
		redraw = true;
	}
	if (Flasher != -1) {
		if (Graphic_Logic()) {
			redraw = true;
			if (Fetch_Stage() >= 7) {
				Set_Rate(0);
				Set_Stage(0);
				Flasher = -1;
			}
		}
	}
	bool flash_active = Map.unknown_53A0 > Frame;
	if (flash_active) {
		redraw = true;
	}
	bool building_tab = ID == 0 || ID == 1;
	if (building_tab) {
		for (int index = 0; index < BuildableCount; index++) {
			if (Buildables[index].BuildableType == RTTI_SPECIAL) {
				SuperClass * super = PlayerPtr->SuperWeapon[Buildables[index].BuildableID];
				if (super && super->ShouldFlashTab()) {
					goto flash;
				}
			} else {
				FactoryClass * factory = Buildables[index].Factory;
				if (factory && factory->Has_Completed()) {
					TechnoClass * object = factory->Get_Object();
					if (object && object->Fetch_RTTI() == RTTI_BUILDING) {
						goto flash;
					}
				}
			}
		}
		TabButtons[ID].StopFlashing();
	}
	goto building;
flash:
	{
		int frame = Frame;
		int length = 10 - frame % 10;
		TabButtons[ID].StartFlashing(10, length, ((frame + length) / 10) % 2 == 0);
		Map.IsForceCompleteRedraw = true;
		Map.Flag_To_Redraw();
	}
building:
	if (IsBuilding) {
		for (int index = 0; index < BuildableCount; index++) {
			FactoryClass * factory = Buildables[index].Factory;
			bool changed = factory && factory->Has_Changed();
			if (changed) {
				redraw = true;
				bool completed = factory->Has_Completed();
				if (completed) {
					TechnoClass * pending = factory->Get_Object();
					if (pending) {
						switch (pending->Fetch_RTTI()) {
						case RTTI_BUILDING: {
							VoxClass::Play("EVA_ConstructionComplete");
							SetSidebarTabBuilding(As_Building(pending));
							break;
						}
						case RTTI_UNIT:
						case RTTI_AIRCRAFT:
						case RTTI_INFANTRY:
							OutList.Add(EventClass(pending->Owner(), EventClass::PLACE, pending->Fetch_RTTI(), -1,
								pending->Techno_Type_Class()->Naval, CELL_NONE));
							Buildables[index].unknown_10 = 0;
							break;
						}
					}
				}
			}
		}
	}
	for (int index = 0; index < BuildableCount; index++) {
		if (Buildables[index].unknown_10 == 1) {
			FactoryClass * factory = Buildables[index].Factory;
			if (factory && (!factory->Is_Building() || factory->Is_On_Hold())) {
				Buildables[index].Progress.Set_Rate(0);
				Buildables[index].Progress.Set_Stage(0);
			}
			bool advanced = Buildables[index].Progress.Graphic_Logic();
			if (advanced) {
				redraw = true;
				if (Buildables[index].Progress.Fetch_Stage() >= 53) {
					Buildables[index].Progress.Set_Rate(0);
				}
			}
		}
	}
	if (AllowedToDraw && PlayerPtr == ObserverHouse) {
		for (int index = 0; index < Map.DiplomacyNumHouses; index++) {
			HouseClass * house = Map.DiplomacyHouses[index];
			if (house) {
				if (Map.unknown_550C && Session.Type == GAME_INTERNET) {
					Ladder * stats = Copy_Player_Ladder_Record(house->UIName);
					if (stats) {
						Map.DiplomacyRung[index] = stats->rung;
						Map.DiplomacyPoints[index] = stats->points;
						Map.DiplomacyWins[index] = stats->wins;
						Map.DiplomacyLosses[index] = stats->losses;
						Map.DiplomacyDisconnects[index] = stats->disconnects;
						Map.DiplomacyWinStreak[index] = stats->win_streak;
						delete stats;
						redraw = true;
					}
				}
				if (Map.DiplomacyKills[index] != Kills_Of(house) ||
					Map.DiplomacyOwned[index] != Owned_Of(house) ||
					Map.DiplomacyCredits[index] != Money_Of(house) ||
					Map.DiplomacyColors[index] != Color_Of(house)) {
					redraw = true;
					Map.DiplomacyKills[index] = Kills_Of(house);
					Map.DiplomacyOwned[index] = Owned_Of(house);
					Map.DiplomacyCredits[index] = Money_Of(house);
					Map.DiplomacyColors[index] = Color_Of(house);
				}
			}
		}
		Map.unknown_550C = false;
	}
	if (redraw) {
		Map.RepaintSidebar(Map.ActiveTabIndex);
		Flag_To_Redraw();
		Map.IsForceCompleteRedraw = true;
		IsToBlitSidebar = true;
	}
	return redraw;
}

// FUNCTION: GAMEMD 0x006A92E0
unsigned short const * SidebarClass::StripClass::Help_Text(int id)
{
	int i = id + TopIndex * 2;
	if (GameActive) {
		if (i < BuildableCount && BuildableCount < MAX_BUILDABLES) {
			if (Buildables[i].BuildableType == RTTI_SPECIAL) {
				return (unsigned short const *)SuperWeaponTypes[Buildables[i].BuildableID]->UIName;
			}
			TechnoTypeClass const * choice = Fetch_Techno_Type(Buildables[i].BuildableType, Buildables[i].BuildableID);
			if (choice) {
				if (Map.IsCameoText) {
					swprintf(Sidebar_TooltipBuffer, StringTable::LoadString("TXT_MONEY_FORMAT_1", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 3180), choice->Cost_Of(PlayerPtr));
				} else {
					swprintf(Sidebar_TooltipBuffer, StringTable::LoadString("TXT_MONEY_FORMAT_2", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 3182), choice->UIName, choice->Cost_Of(PlayerPtr));
				}
				int n = wcslen(Sidebar_TooltipBuffer);
				if (n > 0) {
					wchar_t * text = Sidebar_TooltipBuffer;
					do {
						if (*text == L' ') {
							*text = L'\n';
						}
						text++;
					} while (--n);
				}
				return (unsigned short const *)Sidebar_TooltipBuffer;
			}
		}
	}
	return NULL;
}

// FUNCTION: GAMEMD 0x006A93F0
void SidebarClass::StripClass::AddButtons(void)
{
	AllowedToDraw = true;
	Activate();
}

// FUNCTION: GAMEMD 0x006A94B0
void SidebarClass::StripClass::RemoveButtons(void)
{
	AllowedToDraw = false;
	Deactivate();
}

// FUNCTION: GAMEMD 0x006A94F0
int SidebarClass::StripClass::GetCameoProgress(int index)
{
	int progress = 0;
	if (Buildables[index].Factory) {
		progress = Buildables[index].Factory->Completion();
	}
	if (Buildables[index].unknown_10 == 1) {
		int stage = Buildables[index].Progress.Fetch_Stage();
		if (stage > progress) {
			progress = (progress + stage) / 2;
		}
	}
	return progress;
}

namespace Drawing { extern RGBClass TooltipColor; }
extern wchar_t Sidebar_ObserverHouseName[];
ConvertClass * Get_Yuri_Flag_Convert(void);
void __fastcall Print_Cameo_Text(wchar_t const * text, Point2D const & point, Rect const & window, int width);
void __fastcall ODFillRectTrans(Rect * rect, Surface * surface, unsigned short color, int alpha);

// FUNCTION: GAMEMD 0x006A9540
void SidebarClass::StripClass::Draw_It(bool complete)
{
	if (AllowedToDraw) {
		if (IsToRedraw || complete) {
			IsToRedraw = false;
			IsToBlitSidebar = true;
			Rect cliprect;
			cliprect.X = 0;
			cliprect.Y = 0;
			cliprect.Width = SidebarSurface->Get_Width();
			cliprect.Height = SidebarSurface->Get_Height();

			bool inproduction = false;
			int scan = 0;
			if (PlayerPtr == ObserverHouse) {
				scan = BuildableCount;
			}
			for (; scan < BuildableCount; scan++) {
				if (Buildables[scan].unknown_10 == 1 || Buildables[scan].unknown_10 == 2) {
					inproduction = true;
					break;
				}
			}

			int rows = Map.Max_Visible() + (IsScrolling ? 1 : 0);
			int columns = 2;
			int row = 0;

			if (PlayerPtr == ObserverHouse) {
				row = rows;
			}
			for (; row < rows; row++) {
				for (int col = 0; col < columns; col++) {
					bool redraw = complete;
					int stage = 0;
					ShapeSet const * shapefile = NULL;
					FactoryClass * factory = NULL;
					wchar_t const * state = NULL;
					int index = (row + TopIndex) * columns + col;
					bool production = false;
					bool completed = false;
					bool darken = false;
					int x = X + SidebarClass::Cameos_Width(col) - SidebarRect.X;
					int y = Y + SidebarClass::Cameos_Height(row);
					bool hover = false;
					SelectClass & button = SelectButton[ID * 60 + row * columns + col];

					if (IsScrolling) {
						y -= Sidebar_CameoRowHeight - Slid;
					}

					wchar_t const * name = NULL;
					TechnoTypeClass const * obj = NULL;

					if (index < BuildableCount) {
						hover = button.Is_Hover_Live();

						if (Buildables[index].BuildableType != RTTI_SPECIAL) {
							obj = Fetch_Techno_Type(Buildables[index].BuildableType, Buildables[index].BuildableID);
							if (obj != NULL) {
								name = obj->UIName;

								bool isbusy = false;
								if (obj->Fetch_RTTI() == RTTI_BUILDINGTYPE && inproduction) {
									isbusy = true;
								} else if (obj->Who_Can_Build_Me(true, true, true, PlayerPtr) == NULL) {
									isbusy = true;
								} else {
									TechnoTypeClass const * type = Fetch_Techno_Type(Buildables[index].BuildableType, Buildables[index].BuildableID);
									production = PlayerPtr->Can_Build(type, false, false) == -1;
									bool limited = PlayerPtr->Has_Reached_Build_Limit(type);
									if (production || limited) {
										isbusy = true;
									}
								}

								shapefile = (ShapeSet const *)obj->Get_Cameo_Data();
								factory = Buildables[index].Factory;
								if (factory != NULL) {
									production = true;
									completed = factory->Has_Completed();
									if (completed) {
										state = StringTable::LoadString("TXT_READY", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 3411);
									} else {
										redraw = true;
									}
									stage = GetCameoProgress(index);
									darken = false;
								} else {
									darken = isbusy;
									production = false;
									switch (Buildables[index].unknown_10) {
										case 1:
											redraw = true;
											production = true;
											stage = GetCameoProgress(index);
											darken = false;
											break;

										case 3:
											production = true;
											completed = true;
											darken = false;
											break;

										case 2:
											production = true;
											completed = false;
											darken = true;
											stage = GetCameoProgress(index);
											break;

										case 0:
											if (!complete) {
												continue;
											}
											break;
									}
								}
							} else {
								darken = false;
							}
						} else {
							SuperWeaponType spc = SuperWeaponType(Buildables[index].BuildableID);
							name = SuperWeaponTypes[spc]->UIName;
							shapefile = Get_Special_Cameo(spc);

							production = true;
							completed = PlayerPtr->SuperWeapon[spc]->ShouldDrawProgress() == false;
							state = PlayerPtr->SuperWeapon[spc]->NameReadiness();
							stage = PlayerPtr->SuperWeapon[spc]->Anim_Stage();
							darken = false;
							redraw = true;
						}
					} else {
						production = false;
					}

					Rect rect(0, 0, x + 60, y + 48);
					if (!redraw) {
						continue;
					}

					if (shapefile != NULL) {
						Draw_Shape(*SidebarSurface, *CameoDrawer, shapefile, 0, Point2D(x, y), rect, SHAPE_WIN_REL);
					}

					if (hover) {
						Rect box(x, y, 60, 48);
						RGBClass color = Drawing::TooltipColor;
						int pixel = DSurface::Build_Hicolor_Pixel(color.Get_Red(), color.Get_Green(), color.Get_Blue());
						SidebarSurface->Draw_Rect(rect, box, pixel);
					}

					if (darken) {
						Draw_Shape(*SidebarSurface, *SidebarDrawer, (ShapeSet const *)FileSystem::DARKEN_SHP, 0, Point2D(x, y), rect, ShapeFlags_Type(SHAPE_WIN_REL|SHAPE_DARKEN));
					}

#ifdef RA2_MODERN_BUILD
					if (index < BuildableCount && Buildables[index].FlashEndFrame > Frame && Frame % 16 > 8) {
#else
					if (Buildables[index].FlashEndFrame > Frame && Frame % 16 > 8) {
#endif
						Draw_Shape(*SidebarSurface, *SidebarDrawer, (ShapeSet const *)FileSystem::DARKEN_SHP, 0, Point2D(x, y), rect, ShapeFlags_Type(SHAPE_WIN_REL|SHAPE_TRANSLUCENT50));
					}

					if (name != NULL) {
						Print_Cameo_Text(name, Point2D(x, y + 36), cliprect, 60);
					}

					int color = DSurface::Build_Hicolor_Pixel(Drawing::TooltipColor);
					bool hasqueuecount = false;
					if (obj != NULL) {
						FactoryClass * builder = PlayerPtr->Fetch_Factory(obj->Fetch_RTTI(), obj->Naval, 0);
						if (builder != NULL) {
							int total = builder->Total(obj);
							if (total > 1 || total > 0 && !builder->Is_Currently_Producing(obj)) {
								wchar_t buffer[256];
								swprintf(buffer, L"%d", total);
								TextPrintType style = TextPrintType(0x242);
								Point2D pt(x + 60, y + 1);
								Rect box = Drawing_GetTextDimensions(buffer, pt, style, 2, 1);
								ODFillRectTrans(&box, SidebarSurface, 0, 0xaf);
								Fancy_Text_Print_Wide(L"%d", SidebarSurface, &cliprect, &pt, color, 0, style, total);
								hasqueuecount = true;
							}
						}
					}

					if (production) {
						if (state != NULL) {
							TextPrintType style = TextPrintType(0x142);
							Point2D pt(x + 30, y + 1);
							Rect box = Drawing_GetTextDimensions(state, pt, style, 2, 1);
							ODFillRectTrans(&box, SidebarSurface, 0, 0xaf);
							Fancy_Text_Print_Wide(state, SidebarSurface, &cliprect, &pt, color, 0, style);
						}

						if (!completed) {
							Draw_Shape(*SidebarSurface, *SidebarDrawer, (ShapeSet const *)FileSystem::GCLOCK2_SHP, stage + 1, Point2D(x, y), rect, ShapeFlags_Type(SHAPE_WIN_REL|SHAPE_TRANSLUCENT50));

							if (factory && !factory->Is_Building() || Buildables[index].unknown_10 == 2) {
								wchar_t const * hold = StringTable::LoadString("TXT_HOLD", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 3636);
								if (hasqueuecount) {
									TextPrintType style = TextPrintType(0x42);
									Point2D pt(x + 2, y + 1);
									Rect box = Drawing_GetTextDimensions(hold, pt, style, 2, 1);
									ODFillRectTrans(&box, SidebarSurface, 0, 0xaf);
									Fancy_Text_Print_Wide(hold, SidebarSurface, &cliprect, &pt, color, 0, style);
								} else {
									TextPrintType style = TextPrintType(0x142);
									Point2D pt(x + 30, y + 1);
									Rect box = Drawing_GetTextDimensions(hold, pt, style, 2, 1);
									ODFillRectTrans(&box, SidebarSurface, 0, 0xaf);
									Fancy_Text_Print_Wide(hold, SidebarSurface, &cliprect, &pt, color, 0, style);
								}
							}
						}
					}
				}
			}

			if (PlayerPtr == ObserverHouse) {
				int count = rows / 2;
				for (row = 0; row < count; row++) {
					int index = row + TopIndex;
					int x = X - SidebarRect.X;
					int y = Y + SidebarClass::Cameos_Height(row * 2);
					if (index >= Map.DiplomacyNumHouses) {
						break;
					}
					HouseClass * house = Map.DiplomacyHouses[index];
					if (house == NULL) {
						break;
					}

					if (house->Class != NULL) {
						ShapeSet const * logo = NULL;
						switch (house->Class->Side) {
							case 0:
								logo = (ShapeSet const *)Sidebar_AlliedObserverLogoShape;
								break;
							case 1:
								logo = (ShapeSet const *)Sidebar_SovietObserverLogoShape;
								break;
							case 2:
								logo = (ShapeSet const *)Sidebar_YuriObserverLogoShape;
								break;
						}
						if (logo != NULL) {
							Rect rect(0, 0, x + logo->Get_Width(), y + logo->Get_Height());
							Draw_Shape(*SidebarSurface, *Sidebar_ObserverDrawer, logo, 0, Point2D(x, y), rect, SHAPE_WIN_REL);
						}
					}

					if (house->Class != NULL) {
						ShapeSet const * flag = NULL;
						int country = house->Class->House;
						switch (country) {
							case -2: flag = (ShapeSet const *)Sidebar_RandomFlagShape; break;
							case 0: flag = (ShapeSet const *)Sidebar_USAFlagShape; break;
							case 1: flag = (ShapeSet const *)Sidebar_KoreanFlagShape; break;
							case 2: flag = (ShapeSet const *)Sidebar_FrenchFlagShape; break;
							case 3: flag = (ShapeSet const *)Sidebar_GermanFlagShape; break;
							case 4: flag = (ShapeSet const *)Sidebar_BritishFlagShape; break;
							case 5: flag = (ShapeSet const *)Sidebar_LibyanFlagShape; break;
							case 6: flag = (ShapeSet const *)Sidebar_IraqiFlagShape; break;
							case 7: flag = (ShapeSet const *)Sidebar_CubanFlagShape; break;
							case 8: flag = (ShapeSet const *)Sidebar_RussianFlagShape; break;
							case -3: flag = (ShapeSet const *)Sidebar_ObserverFlagShape; break;
							case 9: flag = (ShapeSet const *)Sidebar_YuriFlagShape; break;
						}
						if (flag != NULL) {
							if (country == 9) {
								ConvertClass * drawer = Get_Yuri_Flag_Convert();
								Rect rect(0, 0, x + flag->Get_Width() + 70, y + flag->Get_Height() + 70);
								Draw_Shape(*SidebarSurface, *drawer, flag, 0, Point2D(x + 70, y + 70), rect, SHAPE_WIN_REL);
							} else {
								Rect rect(0, 0, x + flag->Get_Width() + 70, y + flag->Get_Height() + 70);
								Draw_Shape(*SidebarSurface, *Sidebar_ObserverDrawer, flag, 0, Point2D(x + 70, y + 70), rect, SHAPE_WIN_REL);
							}
						}
					}

					wchar_t text[64];
					wchar_t rank[20];
					wchar_t kills[20];
					wchar_t owned[20];
					wchar_t money[20];

					wcscpy(Sidebar_ObserverHouseName, house->UIName);
					if (Session.Type == GAME_INTERNET) {
						_itow(Map.DiplomacyRung[index], rank, 10);
					}
					_itow(Map.DiplomacyKills[index], kills, 10);
					_itow(Map.DiplomacyOwned[index], owned, 10);
					_itow(Map.DiplomacyCredits[index], money, 10);
					ColorScheme * scheme = Map.DiplomacyColors[index];

					if (IsScrolling) {
						y -= Sidebar_CameoRowHeight - Slid;
					}

					Point2D pt(x + 8, y + 4);
					Fancy_Text_Print_Wide(Sidebar_ObserverHouseName, SidebarSurface, &cliprect, &pt, scheme, 0, TextPrintType(0x42));

					if (Session.Type == GAME_INTERNET) {
						pt.Y += 17;
						if (Map.DiplomacyRung[index] < 1) {
							wcscpy(text, StringTable::LoadString("TXT_UNRANKED", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 3781));
						} else {
							swprintf(text, StringTable::LoadString("GUI:ObsRank", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 3785), rank);
						}
						Fancy_Text_Print_Wide(text, SidebarSurface, &cliprect, &pt, scheme, 0, TextPrintType(0x42));
					}

					pt.Y += 17;
					swprintf(text, StringTable::LoadString("GUI:ObsKills", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 3807), kills);
					Fancy_Text_Print_Wide(text, SidebarSurface, &cliprect, &pt, scheme, 0, TextPrintType(0x42));

					pt.Y += 17;
					swprintf(text, StringTable::LoadString("GUI:ObsUnits", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 3822), owned);
					Fancy_Text_Print_Wide(text, SidebarSurface, &cliprect, &pt, scheme, 0, TextPrintType(0x42));

					pt.Y += 17;
					swprintf(text, StringTable::LoadString("GUI:ObsCredits", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 3835), money);
					Fancy_Text_Print_Wide(text, SidebarSurface, &cliprect, &pt, scheme, 0, TextPrintType(0x42));
				}
			}

			LastSlid = Slid;
		}
	}
}

// FUNCTION: GAMEMD 0x006AACE0
void SidebarClass::StripClass::SelectClass::Set_Owner(StripClass & strip, int index)
{
	Strip = &strip;
	Index = index;
}

#ifndef RA2_MODERN_BUILD
extern bool UserInputLocked;
#endif

// FUNCTION: GAMEMD 0x006AA600
bool SidebarClass::StripClass::Recalc(void)
{
	int ok;

	if (Debug_Map || !BuildableCount) {
		return(false);
	}

	bool scroll = false;
#ifdef RA2_MODERN_BUILD
	int const page_slots = Map.GetVisibleCameoCount();
	int const max_visible = max(0, min(page_slots, BuildableCount - 2 * TopIndex));
#else
	int max_visible = Map.GetVisibleCameoCount();
#endif
	SmartPtr<BuildType> unshifted(new BuildType[max_visible]);

	for (int i = 0; i < max_visible; i++) {
		if (i + 2 * TopIndex < BuildableCount) {
			unshifted[i] = Buildables[i + 2 * TopIndex];
		}
	}

	bool redraw = false;
	for (int index = 0; index < BuildableCount; index++) {
		TechnoTypeClass const * tech = Fetch_Techno_Type(Buildables[index].BuildableType, Buildables[index].BuildableID);
		if (tech != NULL) {
			BuildingClass const * who = tech->Who_Can_Build_Me(true, false, false, PlayerPtr);
			ok = who != NULL && who->House->Can_Build(tech, false, true);
		} else {
			if ((unsigned)Buildables[index].BuildableID < (unsigned)PlayerPtr->SuperWeapon.Count()) {
				ok = PlayerPtr->SuperWeapon[Buildables[index].BuildableID]->Is_Present();
			} else {
				ok = false;
			}
		}

		if (!ok) {
			if (Buildables[index].Factory != NULL) {
				RTTIType object_type = Buildables[index].BuildableType;
				int object_id = Buildables[index].BuildableID;
				OutList.Add(EventClass(PlayerPtr->HeapID, EventClass::ABANDON,
					object_type, object_id, tech->Naval));
				if (Buildables[index].BuildableType == RTTI_BUILDINGTYPE ||
					Buildables[index].BuildableType == RTTI_BUILDING) {
					Map.PendingObjectPtr = NULL;
					Map.PendingObject = NULL;
					Map.PendingHouse = HOUSE_NONE;
					Map.Set_Cursor_Shape(NULL);
				}
			}
			if (tech != NULL && PlayerPtr->Fetch_Factory(tech->Fetch_RTTI(), tech->Naval, 0)) {
				OutList.Add(EventClass(PlayerPtr->HeapID, EventClass::ABANDON_ALL,
					Buildables[index].BuildableType, Buildables[index].BuildableID, tech->Naval));
			}

			for (int i = 0; i < max_visible; i++) {
				if (unshifted[i] == Buildables[index]) {
					unshifted[i] = BuildType(0, RTTI_NONE);
				}
			}

			if (BuildableCount > 1 && index < BuildableCount-1) {
				memmove(&Buildables[index], &Buildables[index+1], sizeof(Buildables[0])*((BuildableCount-index)-1));
			}
			redraw = true;
			scroll = true;
			int last = BuildableCount - 1;
			Buildables[last].Factory = NULL;
			Buildables[last].BuildableID = 0;
			Buildables[last].BuildableType = RTTI_NONE;
			Buildables[last].IsAlt = 0;
			Buildables[last].unknown_10 = 0;
			Buildables[last].Progress.Set_Stage(0);
			Buildables[last].Progress.Set_Rate(0);
			Buildables[last].FlashEndFrame = 0;
			IsToRedraw = true;
			BuildableCount--;
			index--;
		}
	}

	Map.DisableTabIfEmpty(ID);

	if (scroll) {
		BuildType const * previous = unshifted;
		bool got_old = false;
		bool got_new = false;

		int oldpos;
		for (oldpos = 0; oldpos < max_visible; oldpos++) {
			if (previous[oldpos] != BuildType(0, RTTI_NONE)) {
				got_old = true;
				break;
			}
		}

		int newpos;
		if (got_old && BuildableCount != 0) {
			for (newpos = 0; newpos < BuildableCount; newpos++) {
				if (Buildables[newpos] == previous[oldpos]) {
					got_new = true;
					break;
				}
			}
		}

		if (got_old && got_new) {
			TopIndex -= (oldpos - newpos) / 2;
#ifdef RA2_MODERN_BUILD
			TopIndex = max(0, min(TopIndex, (BuildableCount - page_slots + 1) / 2));
#else
			TopIndex = MAX(0, MIN(TopIndex, (BuildableCount - max_visible) / 2));
#endif
		} else {
			TopIndex = 0;
		}
		Map.IsForceCompleteRedraw = true;
	}

	delete[] unshifted;
	return(redraw);
}

// FUNCTION: GAMEMD 0x006AAD00
// SidebarClass::StripClass::SelectClass::Action
int SidebarClass::StripClass::SelectClass::Action(
	unsigned flags, KeyNumType &key, int modifier)
{
	if (Strip == 0) {
		return 1;
	}

	TechnoTypeClass const *choice = 0;
	int spc = -1;

	int index = Strip->TopIndex * 2 + Index;
#ifdef RA2_MODERN_BUILD
	if (index >= Strip->BuildableCount) {
		Map.Override_Mouse_Shape(MOUSE_NORMAL, false);
		ControlClass::Action(0, key, 0);
		return 1;
	}
#endif
	RTTIType kind = Strip->Buildables[index].BuildableType;
	int id = Strip->Buildables[index].BuildableID;
	int arg = Strip->Buildables[index].IsAlt;
	FactoryClass *factory = Strip->Buildables[index].Factory;

	Map.Override_Mouse_Shape(MOUSE_NORMAL, false);
	bool multiple = (modifier & 1) != 0;

	if (index < Strip->BuildableCount) {
		if (kind != RTTI_SPECIAL) {
			choice = Fetch_Techno_Type(kind, id);
		} else {
			spc = id;
		}
	}

	if (spc != -1) {
		if (flags & LEFTUP) {
			flags &= ~LEFTUP;
		}
		if (flags & RIGHTPRESS) {
			Map.IsTargettingMode = SUPER_NONE;
		}
		if (flags & LEFTPRESS) {
			if ((unsigned)spc < (unsigned)PlayerPtr->SuperWeapon.Count()) {
				VocClass::PlayGlobal(Rule->GUIBuildSound, 1.0f, 0x2000, NULL);
				SuperClass *super = PlayerPtr->SuperWeapon[spc];
				if (super->CanFire()) {
					if (PlayerPtr->SuperWeapon[spc]->Class->Action == ACTION_NONE) {
						Cell cell;
						cell.X = 0;
						cell.Y = 0;
						OutList.Add(EventClass(
							PlayerPtr->HeapID, EventClass::SPECIAL_PLACE,
							PlayerPtr->SuperWeapon[spc]->Class->HeapID, cell));
					} else {
						Map.PendingObjectPtr = 0;
						Map.PendingObject = 0;
						Map.PendingHouse = HOUSE_NONE;
						Map.Set_Cursor_Shape(NULL);
						Map.Repair_Mode_Control(0);
						Map.Sell_Mode_Control(0);
						Map.IsPowerMode = false;
						Map.IsWaypointMode = false;
						Map.PlaceBeaconMode = false;
						Map.IsTargettingMode = SuperWeaponType(spc);
						Unselect_All();
						VoxClass::Play("EVA_SelectTarget", -1, -1);
					}
				} else {
					super->Impatient_Click();
				}
			}
		}
	} else if (choice != 0) {
		if (flags & LEFTUP) {
			flags &= ~LEFTUP;
		}

		if (flags & RIGHTPRESS) {
			if (factory != 0) {
				if (Map.PendingObjectPtr
					&& Dynamic_Cast<TechnoClass *>(Map.PendingObjectPtr)) {
					Map.PendingObjectPtr = 0;
					Map.PendingObject = 0;
					Map.PendingHouse = HOUSE_NONE;
					Map.Set_Cursor_Shape(NULL);
				}
				if (!factory->Is_Building()) {
					VocClass::PlayGlobal(
						Rule->GUIBuildSound, 1.0f, 0x2000, NULL);
					VoxClass::Play("EVA_Canceled", -1, -1);
					if (multiple) {
						OutList.Add(EventClass(
							PlayerPtr->HeapID, EventClass::ABANDON_ALL,
							kind, id, choice->Naval));
					} else {
						OutList.Add(EventClass(
							PlayerPtr->HeapID, EventClass::ABANDON,
							kind, id, choice->Naval));
					}
				} else {
					VocClass::PlayGlobal(
						Rule->GUIBuildSound, 1.0f, 0x2000, NULL);
					VoxClass::Play("EVA_OnHold", -1, -1);
					OutList.Add(EventClass(
						PlayerPtr->HeapID, EventClass::SUSPEND,
						kind, id, choice->Naval));
					Map.Column[Strip->ID].IsToRedraw = true;
				}
			} else {
				if (Strip->Buildables[index].unknown_10 == 1) {
					Strip->Buildables[index].unknown_10 = 2;
					Strip->Flag_To_Redraw();
					VocClass::PlayGlobal(
						Rule->GUIBuildSound, 1.0f, 0x2000, NULL);
					VoxClass::Play("EVA_OnHold", -1, -1);
					OutList.Add(EventClass(
						PlayerPtr->HeapID, EventClass::SUSPEND,
						kind, id, choice->Naval));
				}
				FactoryClass *fptr =
					PlayerPtr->Fetch_Factory(kind, choice->Naval, arg);
				if (fptr != 0 && fptr->Is_Queued(choice)) {
					VocClass::PlayGlobal(
						Rule->GUIBuildSound, 1.0f, 0x2000, NULL);
					if (multiple) {
						OutList.Add(EventClass(
							PlayerPtr->HeapID, EventClass::ABANDON_ALL,
							kind, id, choice->Naval));
					} else {
						OutList.Add(EventClass(
							PlayerPtr->HeapID, EventClass::ABANDON,
							kind, id, choice->Naval));
					}
				}
			}
		}

		if (flags & LEFTPRESS) {
			if (factory != 0 && (!factory->Is_Building())) {
				if (factory->Has_Completed()) {
					TechnoClass *pending =
						factory->Get_Object();
					if (!pending) {
						if (factory->Get_Special_Item() != -1) {
							Map.IsTargettingMode = SUPER_ANY;
						}
					} else {
						VocClass::PlayGlobal(
							Rule->GUIBuildSound, 1.0f, 0x2000, NULL);
						BuildingClass *builder =
							pending->Who_Can_Build_Me(false, false);
						if (!builder) {
							OutList.Add(EventClass(
								pending->Owner(), EventClass::ABANDON,
								kind, id, choice->Naval));
							VoxClass::Play("EVA_UnableToComply", -1, -1);
						} else if (pending->Fetch_RTTI() == RTTI_BUILDING) {
							PlayerPtr->Manual_Place(
								builder, (BuildingClass *)pending);
						} else {
							OutList.Add(EventClass(
								pending->Owner(), EventClass::PLACE,
								kind, -1, choice->Naval, CELL_NONE));
						}
					}
				} else {
					VocClass::PlayGlobal(
						Rule->GUIBuildSound, 1.0f, 0x2000, NULL);
					if (kind == RTTI_INFANTRYTYPE) {
						VoxClass::Play("EVA_Training", -1, -1);
					} else {
						VoxClass::Play("EVA_Building", -1, -1);
					}
					TechnoTypeClass const *type = Fetch_Techno_Type(
						Strip->Buildables[index].BuildableType,
						Strip->Buildables[index].BuildableID);
					bool naval = type && type->Naval;
					PlayerPtr->Mark_Production_Advance(kind, choice->Naval, arg);
					OutList.Add(EventClass(
						PlayerPtr->HeapID, EventClass::PRODUCE,
						Strip->Buildables[index].BuildableType,
						Strip->Buildables[index].BuildableID, naval));
					Strip->Buildables[index].unknown_10 = 1;
					Strip->Buildables[index].Progress.Set_Stage(
						Strip->GetCameoProgress(index));
					int rate = factory->Build_Rate();
					Strip->Buildables[index].Progress.Set_Rate(rate + 1);
					Strip->Flag_To_Redraw();
					Map.IsForceCompleteRedraw = true;
				}
			} else {
				factory = PlayerPtr->Fetch_Factory(
					kind, choice->Naval, arg);
				TechnoTypeClass const *type = Fetch_Techno_Type(
					Strip->Buildables[index].BuildableType,
					Strip->Buildables[index].BuildableID);
				bool naval = type && type->Naval;
				bool limited = PlayerPtr->Has_Reached_Build_Limit(type);
				bool busy;
				bool produce = false;
				if (factory != 0
					&& (factory->Is_Building()
						|| factory->Has_Production_Target())) {
					busy = true;
					if (kind == RTTI_BUILDINGTYPE) {
						VoxClass::Play("EVA_UnableToComply", -1, -1);
					} else {
						produce = true;
					}
				} else {
					busy = false;
					if (kind == RTTI_INFANTRYTYPE) {
						if (!limited) {
							VoxClass::Play("EVA_Training", -1, -1);
						}
					} else {
						if (!limited) {
							VoxClass::Play("EVA_Building", -1, -1);
						}
					}
					produce = true;
				}

				if (produce) {
					unsigned char queued =
						PlayerPtr->Get_Production_Advance(kind, choice->Naval, arg);
					bool started = false;
					if (!limited) {
						VocClass::PlayGlobal(
							Rule->GUIBuildSound, 1.0f, 0x2000, NULL);
						if (factory == 0 && !queued) {
							PlayerPtr->Mark_Production_Advance(kind, choice->Naval, arg);
							started = true;
						}
						OutList.Add(EventClass(
							PlayerPtr->HeapID, EventClass::PRODUCE,
							Strip->Buildables[index].BuildableType,
							Strip->Buildables[index].BuildableID, naval));
					}
					if (started || !queued) {
						if (!busy && !limited) {
							Strip->Buildables[index].unknown_10 = 1;
							Strip->Flag_To_Redraw();
							TechnoTypeClass const *tech = Fetch_Techno_Type(
								kind, Strip->Buildables[index].BuildableID);
							if (tech) {
								int ahead = Session.MaxAhead;
								if (PlayerPtr->Available_Money()
										>= tech->Cost_Of(PlayerPtr) * ahead / 54
									&& tech->Who_Can_Build_Me(
										true, false, false,
										PlayerPtr)) {
									int time = tech->Time_To_Build();
									if (tech->Fetch_RTTI() == RTTI_BUILDINGTYPE
										&& ((BuildingTypeClass const *)tech)->IsWall) {
										time = time
											* Rule->WallBuildSpeedCoefficient;
									}
									int least = ahead + 15;
									if (time <= least) {
										time = least;
									}
									int steps = time / 54;
									if (steps * 54 < least) {
										steps++;
									}
									if (steps < 1) {
										steps = 1;
									} else if (steps > 255) {
										steps = 255;
									}
									Strip->Buildables[index].Progress.Set_Stage(0);
									Strip->Buildables[index].Progress.Set_Rate(steps);
								}
							}
						}
					}
				}
			}
		}
	} else {
		flags = 0;
	}

	ControlClass::Action(flags, key, 0);
	return 1;
}

// FUNCTION: GAMEMD 0x006AB990
void SidebarClass::StripClass::SelectClass::OnMouseEnter(void)
{
	ToolTips->Save_Timer_Delay();
	ToolTips->Set_Timer_Delay(0);
	IsMouseOver = true;
	Strip->IsToRedraw = true;
	Map.Flag_To_Redraw();
	Map.IsForceCompleteRedraw = true;
	IsToBlitSidebar = true;
}

// FUNCTION: GAMEMD 0x006AB9E0
void SidebarClass::StripClass::SelectClass::OnMouseLeave(void)
{
	ToolTips->Restore_Timer_Delay();
	IsMouseOver = false;
	Strip->IsToRedraw = true;
	Map.Flag_To_Redraw();
	Map.IsForceCompleteRedraw = true;
	IsToBlitSidebar = true;
}

// FUNCTION: GAMEMD 0x006ABA20
bool SidebarClass::StripClass::SelectClass::Is_Hover_Live(void)
{
#ifdef RA2_MODERN_BUILD
	return IsMouseOver && !IgnoreInput;
#else
	return IsMouseOver && !UserInputLocked;
#endif
}

// FUNCTION: GAMEMD 0x006ABA40
int SidebarClass::SBGadgetClass::Action(unsigned flags, KeyNumType & key, int modifier)
{
	Map.Override_Mouse_Shape(MOUSE_NORMAL, false);
	return true;
}

// FUNCTION: GAMEMD 0x006ABA60
bool SidebarClass::StripClass::Factory_Link(FactoryClass * factory, RTTIType type, int id)
{
	for (int index = 0; index < BuildableCount; index++) {
		if (Buildables[index].BuildableType == type && Buildables[index].BuildableID == id) {
			Buildables[index].Factory = factory;
			IsBuilding = true;
			IsToRedraw = true;
			Map.Flag_To_Redraw();
			return true;
		}
	}
	return false;
}

// FUNCTION: GAMEMD 0x006ABAC0
bool SidebarClass::StripClass::HasBuildables(void)
{
	return BuildableCount > 0;
}

// FUNCTION: GAMEMD 0x006ABAD0
bool SidebarClass::Abandon_Production(RTTIType type, int id, FactoryClass * factory)
{
	return Column[GetObjectTabIdx(type, id, false)].Abandon_Production(factory);
}

static inline bool Is_Building(TechnoClass * object)
{
	return object && object->Fetch_RTTI() == RTTI_BUILDING;
}

// FUNCTION: GAMEMD 0x006ABB60
bool SidebarClass::StripClass::Abandon_Production(FactoryClass const * factory)
{
	if (factory && factory->Get_Object() && Is_Building(factory->Get_Object())) {
		As_Building(factory->Get_Object())->ClearSidebarTabObject();
	}
	bool abandoned = false;
	bool idle = true;
	for (int index = 0; index < BuildableCount; index++) {
		if (Buildables[index].Factory == factory) {
			((FactoryClass *)factory)->Abandon();
			Buildables[index].Factory = NULL;
			abandoned = true;
			Buildables[index].unknown_10 = 0;
		} else if (Buildables[index].Factory != NULL) {
			idle = false;
		}
	}
	if (abandoned) {
		IsToRedraw = true;
		Map.Flag_To_Redraw();
		Map.IsForceCompleteRedraw = true;
	}
	if (idle) {
		IsBuilding = false;
	}
	return abandoned;
}


// FUNCTION: GAMEMD 0x006ABC40
void Zoom_Mode_Control(void)
{
	if (Session.Type != GAME_NORMAL) {
		SpecialDialog = SDLG_SPECIAL;
	}
}

// FUNCTION: GAMEMD 0x006ABC60
int SidebarClass::GetObjectTabIdx(RTTIType type, int id, bool naval)
{
	if (type == RTTI_INFANTRY || type == RTTI_INFANTRYTYPE) {
		return 2;
	}
	if (type == RTTI_UNIT || type == RTTI_UNITTYPE || type == RTTI_AIRCRAFT || type == RTTI_AIRCRAFTTYPE) {
		return 3;
	}
	if (type == RTTI_BUILDING || type == RTTI_BUILDINGTYPE) {
		return Build_Category(type, id) == 5;
	}
	if (type == RTTI_SUPERWEAPON || type == RTTI_SUPERWEAPONTYPE || type == RTTI_SPECIAL) {
		return 1;
	}
	return -1;
}

// FUNCTION: GAMEMD 0x006ABCD0
int SidebarClass::GetObjectTabIdxByCat(RTTIType type, int buildCat, bool naval)
{
	if (type == RTTI_INFANTRYTYPE) {
		return 2;
	}
	if (type == RTTI_UNITTYPE || type == RTTI_AIRCRAFTTYPE) {
		return 3;
	}
	if (type == RTTI_BUILDINGTYPE) {
		return buildCat == 5;
	}
	return -1;
}

// FUNCTION: GAMEMD 0x006ABD10
int SidebarClass::FindFirstNonemptyTab(void)
{
	for (int index = 0; index < STRIPS; index++) {
		if (Column[index].BuildableCount > 0) {
			return index;
		}
	}
	return -1;
}


int Sidebar_ScrollDownButtonX;
int Sidebar_ScrollButtonsY;
int Sidebar_ScrollButtonSpacing;

// FUNCTION: GAMEMD 0x006ABD30
void SidebarClass::Reposition_Sidebar(void)
{
	BASECLASS::Reposition_Sidebar();
	UpdateSidebarLayout(false);
	if (!SidebarShape) {
		SidebarShape = (ShapeSet const *)FileSystem::LoadFile("SIDEGDI1.SHP", false);
		SidebarMiddleShape = (ShapeSet const *)FileSystem::LoadFile("SIDEGDI2.SHP", false);
		SidebarBottomShape = (ShapeSet const *)FileSystem::LoadFile("SIDEGDI3.SHP", false);
	}
	Background.Set_Position(SidebarRect.X + 16, TacticalRect.Y);
	Background.Flag_To_Redraw();
	int x = 0;
	int top = RadarButton.Y;
	int y = top + RadarButton.Height;
	if (Options.IsSidebarOnRight) {
		Background.Set_Position(TacticalRect.X + TacticalRect.Width, y);
	} else {
		Background.Set_Position(x, y);
	}
	Background.Set_Size(SidebarSurface->Get_Width(), SidebarSurface->Get_Height() - y);
	Repair.Set_Position(Sidebar_RepairButtonX, Sidebar_RepairButtonY);
	Repair.Flag_To_Redraw();
	Repair.DrawOffset.X = -SidebarRect.X;
	int power_x = Repair.X + Sidebar_SellButtonOffsetX;
	Power.Set_Position(power_x, Repair.Y);
	Power.Flag_To_Redraw();
	Power.DrawOffset.X = -SidebarRect.X;
	for (int index = 0; index < STRIPS; index++) {
		int tab_x = Sidebar_TabButtonsX + Sidebar_TabButtonSpacing * index;
		TabButtons[index].Set_Position(tab_x, Sidebar_TabButtonsY);
		TabButtons[index].Flag_To_Redraw();
		TabButtons[index].DrawOffset.X = -SidebarRect.X;
	}
	Upgrade.Set_Position(Sidebar_ScrollDownButtonX, Sidebar_ScrollButtonsY);
	Upgrade.Flag_To_Redraw();
	Upgrade.DrawOffset.X = -SidebarRect.X;
	int waypoint_x = Sidebar_ScrollDownButtonX + Sidebar_ScrollButtonSpacing;
	Waypoint.Set_Position(waypoint_x, Sidebar_ScrollButtonsY);
	Waypoint.Flag_To_Redraw();
	Waypoint.DrawOffset.X = -SidebarRect.X;
	int rows = Max_Visible();
	int count = rows * COLUMNS;
	for (int strip = 0; strip < STRIPS; strip++) {
		for (int row = 0; row < rows; row++) {
			for (int col = 0; col < COLUMNS; col++) {
				int slot = strip * 60 + row * COLUMNS + col;
				StripClass::SelectClass *button = &StripClass::SelectButton[slot];
				int cameo_y = Sidebar_CameoStripY + Sidebar_CameoRowHeight * row + 1;
				int cameo_x = Sidebar_CameoStripX + Sidebar_CameoColumnWidth * col;
				button->Set_Position(cameo_x, cameo_y);
				button->Flag_To_Redraw();
			}
		}
	}
	if (ToolTips) {
		ToolTip tooltip;
		for (int tab = 0; tab < STRIPS; tab++) {
			tooltip.ID = 203 + tab;
			tooltip.Text = 0;
			ShapeButtonClass const &tab_button = TabButtons[tab];
			tooltip.Region.Set(tab_button.X, tab_button.Y, tab_button.Width, tab_button.Height);
			ToolTips->Remove(tooltip.ID);
			ToolTips->Add(&tooltip);
		}
		for (int index = 0; index < 60; index++) {
			ToolTips->Remove(GADGET_CAMEO + index);
		}
		for (int cameo = 0; cameo < count; cameo++) {
			tooltip.ID = GADGET_CAMEO + cameo;
			tooltip.Text = 0;
			StripClass::SelectClass const &cameo_button = StripClass::SelectButton[cameo];
			tooltip.Region.Set(cameo_button.X, cameo_button.Y, cameo_button.Width, cameo_button.Height);
			tooltip.Flag = true;
			ToolTips->Add(&tooltip);
		}
		tooltip.Flag = false;
		tooltip.ID = 102;
#ifdef RA2_MODERN_BUILD
		tooltip.Text = "TXT_SELL_MODE";
#else
		tooltip.Text = (int)"TXT_SELL_MODE";
#endif
		tooltip.Region.Set(Power.X, Power.Y, Power.Width, Power.Height);
		ToolTips->Remove(tooltip.ID);
		ToolTips->Add(&tooltip);
		tooltip.ID = 101;
#ifdef RA2_MODERN_BUILD
		tooltip.Text = "TXT_REPAIR_MODE";
#else
		tooltip.Text = (int)"TXT_REPAIR_MODE";
#endif
		tooltip.Region.Set(Repair.X, Repair.Y, Repair.Width, Repair.Height);
		ToolTips->Remove(tooltip.ID);
		ToolTips->Add(&tooltip);
		tooltip.ID = 200;
		tooltip.Text = 0;
		tooltip.Region.Set(Waypoint.X, Waypoint.Y, Waypoint.Width, Waypoint.Height);
		ToolTips->Remove(tooltip.ID);
		ToolTips->Add(&tooltip);
		tooltip.ID = 201;
		tooltip.Text = 0;
		tooltip.Region.Set(Upgrade.X, Upgrade.Y, Upgrade.Width, Upgrade.Height);
		ToolTips->Remove(tooltip.ID);
		ToolTips->Add(&tooltip);
	}
}

// FUNCTION: GAMEMD 0x006AC3E0
int SidebarClass::Max_Visible(void)
{
#ifdef RA2_MODERN_BUILD
	return Max_Visible_Cameos();
#else
	int side = Scen->PlayerSideIndex;
	int reserved;
	if (side == 0) {
		reserved = 0x1a;
	} else if (side == 1) {
		reserved = 0x12;
	} else {
		reserved = 0x12;
	}
	return (SidebarRect.Y - Sidebar_CameoStripY - reserved + SidebarRect.Height - 7) / 50;
#endif
}

// FUNCTION: GAMEMD 0x006AC430
int SidebarClass::GetVisibleCameoCount(void)
{
#ifdef RA2_MODERN_BUILD
	return Max_Visible() * COLUMNS;
#else
	int side = Scen->PlayerSideIndex;
	int reserved;
	if (side == 0) {
		reserved = 0x1a;
	} else if (side == 1) {
		reserved = 0x12;
	} else {
		reserved = 0x12;
	}
	return (SidebarRect.Y - Sidebar_CameoStripY - reserved + SidebarRect.Height - 7) / 50 * 2;
#endif
}

#include "bitfont.h"

// FUNCTION: GAMEMD 0x006AC480
void __fastcall Print_Cameo_Text(wchar_t const * text, Point2D const & point, Rect const & window, int width)
{
	if (Map.IsCameoText && text != NULL) {
		Point2D xy = point;
		BitFont * font = BitFont::Instance;
		ColorScheme * scheme = Fetch_Scheme_By_Name("DarkRed", 1);
		RGBClass color = scheme->HSV;
		unsigned pixel = DSurface::Build_Hicolor_Pixel(color);
		LTRBStruct box;
		box.Left = window.X;
		box.Top = window.Y;
		box.Right = window.X + window.Width;
		box.Bottom = window.Y + window.Height;
		font->SetClipMode(true);
		font->SetBounds(&box);
		font->SetColor(pixel);
		int text_width;
		int text_height;
		font->GetTextDimension(text, &text_width, &text_height, width);
		xy.Y += font->field_1C - text_height;
		BitText::Instance->DrawText(font, SidebarSurface, text, xy.X, xy.Y, width, 0, 0, 0, 0);
	}
}

// FUNCTION: GAMEMD 0x006AC5D0
HRESULT SidebarClass::Load(IStream * stream)
{
	return BASECLASS::Load(stream);
}

// FUNCTION: GAMEMD 0x006AC5E0
HRESULT SidebarClass::Save(IStream * stream)
{
	return BASECLASS::Save(stream);
}

// FUNCTION: GAMEMD 0x006AC5F0
void SidebarClass::FlashCameoForType(TechnoTypeClass const * type, int frames)
{
	int id;
	for (id = 0; id < InfantryTypes.Count(); id++) {
		if ((void const *)InfantryTypes[id] == (void const *)type) {
			goto found;
		}
	}
	for (id = 0; id < UnitTypes.Count(); id++) {
		if ((void const *)type == (void const *)UnitTypes[id]) {
			goto found;
		}
	}
	for (id = 0; id < AircraftTypes.Count(); id++) {
		if ((void const *)type == (void const *)AircraftTypes[id]) {
			goto found;
		}
	}
	for (id = 0; id < BuildingTypes.Count(); id++) {
		if ((void const *)type == (void const *)BuildingTypes[id]) {
			goto found;
		}
	}
	return;
found:
	RTTIType rtti = type->Fetch_RTTI();
	int tab;
	if (rtti == RTTI_INFANTRY || rtti == RTTI_INFANTRYTYPE) {
		tab = 2;
	} else if (rtti == RTTI_UNIT || rtti == RTTI_UNITTYPE || rtti == RTTI_AIRCRAFT || rtti == RTTI_AIRCRAFTTYPE) {
		tab = 3;
	} else if (rtti == RTTI_BUILDING || rtti == RTTI_BUILDINGTYPE) {
		tab = Build_Category(rtti, id) == 5;
	} else if (rtti == RTTI_SUPERWEAPON || rtti == RTTI_SUPERWEAPONTYPE || rtti == RTTI_SPECIAL) {
		tab = 1;
	} else {
		return;
	}
	Column[tab].FlashBuildable(id, frames);
#ifdef RA2_MODERN_BUILD
	unknown_53A0 = ::Frame + frames + 1;
#else
	unknown_53A0 = Unsorted::CurrentFrame + frames + 1;
#endif
}

// FUNCTION: GAMEMD 0x006AC740
void SidebarClass::StripClass::FlashBuildable(int id, int frames)
{
	for (int index = 0; index < MAX_BUILDABLES; index++) {
		if (Buildables[index].BuildableID == id) {
#ifdef RA2_MODERN_BUILD
			Buildables[index].FlashEndFrame = ::Frame + frames;
#else
			Buildables[index].FlashEndFrame = Unsorted::CurrentFrame + frames;
#endif
			return;
		}
	}
}

// SYNTHETIC: GAMEMD 0x006AC780
// ??_GSelectClass@StripClass@SidebarClass@@UAEPAXI@Z

// SYNTHETIC: GAMEMD 0x006AC7A0
// ??_GSBGadgetClass@SidebarClass@@UAEPAXI@Z

// FUNCTION: GAMEMD 0x006AC7C0
// SidebarClass::StripClass::BuildType::BuildType

// SYNTHETIC: GAMEMD 0x006AC7F0
// ??_GSidebarClass@@UAEPAXI@Z

// FUNCTION: GAMEMD 0x006AC840
// DisplayClass::DisplayClass

// FUNCTION: GAMEMD 0x006AC870
// StageClass::StageClass

// TEMPLATE: GAMEMD 0x006AC8D0
// ??0?$DynamicVectorClass@VPoint2D@@@@QAE@IPBVPoint2D@@@Z
template class DynamicVectorClass<Point2D>;

#ifndef RA2_MODERN_BUILD
namespace Unsorted { extern int WSDialogCount; }
#endif
// FUNCTION: GAMEMD 0x006A6A00
bool SidebarClass::Scroll(bool up, int column)
{
#ifdef RA2_MODERN_BUILD
	if (_dialog_count) return false;
#else
	if (Unsorted::WSDialogCount) return false;
#endif
	if (column == -1) column = ActiveTabIndex;
	if (Column[column].Scroll(up)) {
		Flag_To_Redraw();
		return true;
	}
	return false;
}

// FUNCTION: GAMEMD 0x006A6AF0
bool SidebarClass::Page(bool up, int column)
{
	if (column == -1) column = ActiveTabIndex;
	if (Column[column].Page(up)) {
		Flag_To_Redraw();
		return true;
	}
	return false;
}

wchar_t Sidebar_DisabledTabTooltip[256];
// FUNCTION: GAMEMD 0x006AC210
char const * SidebarClass::Help_Text(int id)
{
	wchar_t const * text = (wchar_t const *)PowerClass::Help_Text(id);
	if (text) return (char const *)text;
	bool disabled = false;
	if (id == 200) {
		text = StringTable::LoadString("Tip:ScrollUp", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 0x13cd);
#ifdef RA2_MODERN_BUILD
		disabled = !Waypoint.Is_Enabled();
#else
		disabled = !GadgetClass_Is_Enabled(&Waypoint);
#endif
	} else if (id == 201) {
		text = StringTable::LoadString("Tip:ScrollDown", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 0x13d3);
#ifdef RA2_MODERN_BUILD
		disabled = !Upgrade.Is_Enabled();
#else
		disabled = !GadgetClass_Is_Enabled(&Upgrade);
#endif
	} else if (id >= 203 && id < 207) {
		int tab = id - 203;
		if (tab == 0) text = StringTable::LoadString("Tip:Tab1", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 0x13db);
		else if (tab == 1) text = StringTable::LoadString("Tip:Tab2", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 0x13dd);
		else if (tab == 2) text = StringTable::LoadString("Tip:Tab3", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 0x13df);
		else if (tab == 3) text = StringTable::LoadString("Tip:Tab4", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 0x13e1);
#ifdef RA2_MODERN_BUILD
		disabled = !TabButtons[tab].Is_Enabled();
#else
		disabled = !GadgetClass_Is_Enabled(&TabButtons[tab]);
#endif
	} else {
		int rows = Max_Visible_Cameos();
		if (id >= 1000 && id < 1000 + rows * 2) return (char const *)Column[ActiveTabIndex].Help_Text(id - 1000);
	}
	if (disabled) {
		swprintf(Sidebar_DisabledTabTooltip, L"%s\n(%s)", text, StringTable::LoadString("Tip:Disabled", NULL, "D:\\ra2mdpost\\Sidebar.CPP", 0x13f4));
		return (char const *)Sidebar_DisabledTabTooltip;
	}
	return (char const *)text;
}

// FUNCTION: GAMEMD 0x006A8710
void SidebarClass::StripClass::InsertBuildableInOrder(RTTIType type, int id)
{
	BuildableCount++;
	for (int index = 0; index < BuildableCount; index++) {
		RTTIType otherType = Buildables[index].BuildableType;
		int otherID = Buildables[index].BuildableID;
		if (SortsBefore(type, id, otherType, otherID)) {
			for (int move = BuildableCount - 1; move > index; move--) {
				Buildables[move] = Buildables[move - 1];
			}
			Buildables[index].BuildableType = type;
			Buildables[index].BuildableID = id;
			if (type == RTTI_BUILDINGTYPE) Buildables[index].IsAlt = Build_Category(type, id);
			Buildables[index].Factory = NULL;
			Buildables[index].unknown_10 = 0;
			Buildables[index].Progress.Set_Stage(0);
			Buildables[index].Progress.Set_Rate(0);
			Buildables[index].FlashEndFrame = 0;
			return;
		}
	}
}

extern Rect __fastcall Get_Tactical_Viewport_Rect(void);
extern int SidebarWidth;
extern int GScreen_TabBarHeight;

// FUNCTION: GAMEMD 0x006A5130
void SidebarClass::UpdateSidebarLayout(bool full)
{
	if (!full) {
		if (Options.IsSidebarOnRight) {
			SidebarRect.X = TacticalRect.X + TacticalRect.Width;
			SidebarRect.Y = 158;
			SidebarRect.Width = SidebarWidth;
			SidebarRect.Height = TacticalRect.Y + TacticalRect.Height + GScreen_TabBarHeight - 158;
		}
	} else {
		Rect bounds = Get_Tactical_Viewport_Rect();
		SidebarRect.X = bounds.X + bounds.Width;
		SidebarRect.Y = 158;
		SidebarRect.Width = SidebarWidth;
		SidebarRect.Height = bounds.Y + GScreen_TabBarHeight + bounds.Height - 158;
	}

	int side = Scen->PlayerSideIndex;
	Sidebar_CameoRowHeight = 50;
	Sidebar_VisibleStripHeight = Max_Visible() * 50;
	if (side == 0) {
		Sidebar_ScrollButtonsY = Sidebar_CameoStripY + Sidebar_VisibleStripHeight + 7;
		Sidebar_ScrollButtonSpacing = 46;
	} else if (side == 1) {
		Sidebar_ScrollButtonsY = Sidebar_CameoStripY + Sidebar_VisibleStripHeight + 7;
		Sidebar_ScrollButtonSpacing = 45;
	} else {
		Sidebar_ScrollButtonsY = Sidebar_CameoStripY + Sidebar_VisibleStripHeight + 7;
		Sidebar_ScrollButtonSpacing = 45;
	}
	Sidebar_ScrollRate = 50;
	Sidebar_CameoStripX = SidebarRect.X + 22;
	if (side == 0) {
		Sidebar_RepairButtonX = SidebarRect.X + 20;
		Sidebar_TabButtonsX = SidebarRect.X + 26;
		Sidebar_ScrollDownButtonX = SidebarRect.X + 39;
	} else if (side == 1) {
		Sidebar_RepairButtonX = SidebarRect.X + 33;
		Sidebar_TabButtonsX = SidebarRect.X + 20;
		Sidebar_ScrollDownButtonX = SidebarRect.X + 39;
	} else {
		Sidebar_RepairButtonX = SidebarRect.X + 33;
		Sidebar_TabButtonsX = SidebarRect.X + 20;
		Sidebar_ScrollDownButtonX = SidebarRect.X + 39;
	}
}

// SYNTHETIC: GAMEMD 0x006AC890
// ??_EBuildType@StripClass@SidebarClass@@QAEPAXI@Z

wchar_t Sidebar_ObserverHouseName[128];

// Unreferenced initialized storage at 0x0083F8C0.
int Sidebar_InitialValues[2] = {2, 0};
