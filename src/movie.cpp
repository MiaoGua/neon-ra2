// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#include "always.h"
#ifdef RA2_MODERN_BUILD
#include "mt_async_sim.h"
#include "theme.h"
#include "audlevel.h"
#include "auddsnd.h"
#endif
#include "movie.h"
#include "_keyboar.h"
#include "_map.h"
#include "_rect.h"
#include "_surface.h"
#include "ccfile.h"
#include "dbgprint.h"
#include "dsurface.h"
#include "globals.h"
#include "goptions.h"
#include "gscreen.h"
#include "movies.h"
#include "session.h"
#include "vector.h"
#include "vqa.h"
#include "vq.hh"
#include "_xmouse.h"
#include "msglist.h"
#include <math.h>
#include "geometry.h"

// SYNTHETIC: GAMEMD 0x005BEAB0 SYMBOL
// _$E2

// SYNTHETIC: GAMEMD 0x005BEAD0 SYMBOL
// _$E88
// SYNTHETIC: GAMEMD 0x005BEB00 SYMBOL
// _$E91
// SYNTHETIC: GAMEMD 0x005BEB20 SYMBOL
// _$E94
// SYNTHETIC: GAMEMD 0x005BEB40 SYMBOL
// _$E97
// SYNTHETIC: GAMEMD 0x005BEB60 SYMBOL
// _$E100
// SYNTHETIC: GAMEMD 0x005BEB80 SYMBOL
// _$E103
// SYNTHETIC: GAMEMD 0x005BEBA0 SYMBOL
// _$E106
// SYNTHETIC: GAMEMD 0x005BEBE0 SYMBOL
// _$E109
// SYNTHETIC: GAMEMD 0x005BEC10 SYMBOL
// _$E112
// SYNTHETIC: GAMEMD 0x005BEC40 SYMBOL
// _$E115
// SYNTHETIC: GAMEMD 0x005BEC70 SYMBOL
// _$E118
// SYNTHETIC: GAMEMD 0x005BEC80 SYMBOL
// _$E121

extern bool GScreen_MovieAudioSuspended;
#ifndef RA2_MODERN_BUILD
extern void * AudioGroupAttribs1;
extern void * AudioGroupAttribs2;
#endif

void __cdecl DebugString(char const *, ...);
#ifndef RA2_MODERN_BUILD
void Theme_Suspend(void);
#endif
void AudioStreamerLockAllStreams(void);
void AudioStreamerPauseAllStreams(void);
#ifndef RA2_MODERN_BUILD
void __fastcall AudioLevelAdjust_Call(void *, int);
#endif
void Audio_Pause_Channels(void);
void __fastcall AudioSetPrimaryFormat(int, int, int);
void AudioSetDeviceFormat(void);
void Audio_Resume_Channels(void);
void AudioStreamerUnlockAllStreams(void);
void AudioStreamerResumeAllStreams(void);
void AudioStreamerFadeInAllStreams(void);
void Theme_Resume(void);

void Movie_Audio_Resume(void);
void Movie_Audio_Suspend(void);
void __fastcall Ingame_Movie_Subtitle(void * data);

bool __fastcall Movie_Find_Movie_File(char const * name, char * out, bool unused);
MovieHandle * __fastcall OwnerDraw_InitMovieHandle(char const * name, Surface * surface, Rect * bounds);
void Play_Movie(char const * name, ThemeType theme, bool clrscrn_after, bool stretch, bool clrscrn_before, bool fullscreen);

// SYNTHETIC: GAMEMD 0x005BECA0 SYMBOL
// _$E124

// FUNCTION: GAMEMD 0x005BECC0
void Rebuild_Interpolated_Palette(unsigned char * interpal)
{
	for (int y=0; y<SIZE_OF_PALETTE - 1; y++) {
		for (int x=y+1; x<SIZE_OF_PALETTE; x++) {
			*(interpal + (y*SIZE_OF_PALETTE+x)) = *(interpal + (x*SIZE_OF_PALETTE+y));
		}
	}
}

// FUNCTION: GAMEMD 0x005BED20
void Play_Movie(char const * name, ThemeType theme, bool clrscrn_after, bool stretch, bool clrscrn_before)
{
	Play_Movie(name, theme, clrscrn_after, stretch, clrscrn_before, true);
}

// FUNCTION: GAMEMD 0x005BED40
void Play_Movie(char const * name, ThemeType theme, bool clrscrn_after, bool stretch, bool clrscrn_before, bool fullscreen)
{
#ifdef RA2_MODERN_BUILD
	if (MTSimHost::Is_On_Sim_Thread()) {
		MTSimHost::Run_On_Main_Thread([=]() {
			Play_Movie(name, theme, clrscrn_after, stretch, clrscrn_before, fullscreen);
		});
		return;
	}
	if (MTSimHost::Has_Deferred_Close() || MTSimHost::Is_Terminal_Shutdown() || MainWindow == NULL) {
		return;
	}
	MTSimHost::ScopedModalLoopGuard sync_movie_modal_guard(!MTSimHost::Is_In_Main_Thread_Checkpoint());
#endif
	char buffer[256];
	if (!Movie_Find_Movie_File(name, buffer, true)) {
		return;
	}
	if (Session.Type != GAME_NORMAL) {
		return;
	}
	Keyboard->Clear();
	char * ext = strrchr(buffer, '.');
	if (ext != NULL && stricmp(ext, ".bik") == 0) {
#ifdef RA2_MODERN_BUILD
		DebugString("Play_Movie() as Bink!\n");
		BinkHandle bink(buffer);
		if (bink.Bink == NULL) {
			DebugString("Skipping Bink movie '%s' (decoder unavailable)\n", buffer);
			return;
		}
		if (MouseCursor != NULL) {
			MouseCursor->Hide_Mouse();
		}
		if (clrscrn_before && HiddenSurface != NULL) {
			HiddenSurface->Fill(0);
			Update_Visible_Surface(true, HiddenSurface);
		}
		if (fullscreen == true) {
			bink.Flag = true;
		}
		Movie_Audio_Suspend();
		Audio_Pause_Channels();
		AudioSetPrimaryFormat(0xAC44, 0x10, 2);
		if (!MTSimHost::Has_Deferred_Close() && !MTSimHost::Is_Terminal_Shutdown() && MainWindow != NULL) {
			bink.Play();
		}
		if (!MTSimHost::Is_Terminal_Shutdown() && MainWindow != NULL) {
			AudioSetDeviceFormat();
			Audio_Resume_Channels();
			Movie_Audio_Resume();
		}
		if (!MTSimHost::Has_Deferred_Close() && !MTSimHost::Is_Terminal_Shutdown() && MainWindow != NULL) {
			if (clrscrn_after == true && HiddenSurface != NULL) {
				HiddenSurface->Fill(0);
				Update_Visible_Surface(true, HiddenSurface);
			}
			if (Keyboard != NULL) {
				Keyboard->Clear();
			}
			if (MouseCursor != NULL) {
				MouseCursor->Show_Mouse();
			}
			Map.Flag_To_Redraw(GS_REDRAW_ALL);
		}
		return;
#else
		DebugString("Play_Movie() as Bink!\n");
		MouseCursor->Hide_Mouse();
		if (clrscrn_before) {
			HiddenSurface->Fill(0);
			Update_Visible_Surface(true, HiddenSurface);
		}
		BinkHandle bink(buffer);
		if (fullscreen == true) {
			bink.Flag = true;
		}
		Movie_Audio_Suspend();
		Audio_Pause_Channels();
		AudioSetPrimaryFormat(0xAC44, 0x10, 2);
		bink.Play();
		AudioSetDeviceFormat();
		Audio_Resume_Channels();
		Movie_Audio_Resume();
		if (clrscrn_after == true) {
			HiddenSurface->Fill(0);
			Update_Visible_Surface(true, HiddenSurface);
		}
		Keyboard->Clear();
		MouseCursor->Show_Mouse();
		Map.Flag_To_Redraw(GS_REDRAW_ALL);
		return;
#endif
	}

	Keyboard->Clear();
	VQHandle * vqa = Movie_Create(buffer, AlternateSurface, Rect(0,0,0,0), Rect(0,0,0,0), int(Options.VoiceVolume * 255.0), 1);
	if (vqa != NULL) {
		if (vqa->VQA->Get_VQA_Width() < 320 && vqa->VQA->Get_VQA_Height() < 200) {
			Movie_Destroy(vqa);
			delete vqa;
			return;
		}
		bool dostretch = (stretch == true && Options.StretchMovies == true);
		if (DSurface::AllowStretchBlits == true && dostretch == true) {
			if (vqa->InitialRect.Width < VisibleRect.Width && vqa->InitialRect.Height < VisibleRect.Height) {
				float ratio = ((float)VisibleRect.Width / (float)vqa->InitialRect.Width);
				vqa->StretchRect.Width = VisibleRect.Width;
				vqa->StretchRect.Height = (int)(vqa->InitialRect.Height * ratio);
				vqa->StretchRect.X = 0;
				vqa->StretchRect.Y = (VisibleRect.Height - vqa->StretchRect.Height) / 2;
				DebugString("Stretching movie %dx%d -> %dx%d\n", vqa->InitialRect.Width, vqa->InitialRect.Height, vqa->StretchRect.Width, vqa->StretchRect.Height);
			}
		}
#ifdef RA2_MODERN_BUILD
		if (MouseCursor != NULL) {
			MouseCursor->Hide_Mouse();
		}
		if (clrscrn_before && HiddenSurface != NULL) {
			HiddenSurface->Fill(0);
			Update_Visible_Surface(true, HiddenSurface);
		}
		Movie_Audio_Suspend();
		Audio_Pause_Channels();
		AudioSetPrimaryFormat(0xAC44, 0x10, 2);
		if (!MTSimHost::Has_Deferred_Close() && !MTSimHost::Is_Terminal_Shutdown() && MainWindow != NULL) {
			Movie_Play(vqa, true, theme, false);
		}
		if (!MTSimHost::Is_Terminal_Shutdown() && MainWindow != NULL) {
			AudioSetDeviceFormat();
			Audio_Resume_Channels();
			Movie_Audio_Resume();
		}
		Movie_Destroy(vqa);
		delete vqa;
		if (!MTSimHost::Has_Deferred_Close() && !MTSimHost::Is_Terminal_Shutdown() && MainWindow != NULL) {
			if (clrscrn_after == true && HiddenSurface != NULL) {
				HiddenSurface->Fill(0);
				Update_Visible_Surface(true, HiddenSurface);
			}
			if (MouseCursor != NULL) {
				MouseCursor->Show_Mouse();
			}
			Map.Flag_To_Redraw(GS_REDRAW_ALL);
			if (Keyboard != NULL) {
				Keyboard->Clear();
			}
		}
#else
		MouseCursor->Hide_Mouse();
		if (clrscrn_before) {
			HiddenSurface->Fill(0);
			Update_Visible_Surface(true, HiddenSurface);
		}
		Movie_Audio_Suspend();
		Audio_Pause_Channels();
		AudioSetPrimaryFormat(0xAC44, 0x10, 2);
		Movie_Play(vqa, true, theme, false);
		AudioSetDeviceFormat();
		Audio_Resume_Channels();
		Movie_Audio_Resume();
		Movie_Destroy(vqa);
		delete vqa;
		if (clrscrn_after == true) {
			HiddenSurface->Fill(0);
			Update_Visible_Surface(true, HiddenSurface);
		}
		MouseCursor->Show_Mouse();
		Map.Flag_To_Redraw(GS_REDRAW_ALL);
		Keyboard->Clear();
#endif
	}
}

// FUNCTION: GAMEMD 0x005BF180
void __fastcall Play_Movie_Simple(char const * name)
{
#ifdef RA2_MODERN_BUILD
	if (MTSimHost::Is_On_Sim_Thread()) {
		MTSimHost::Run_On_Main_Thread([=]() { Play_Movie_Simple(name); });
		return;
	}
	if (MTSimHost::Has_Deferred_Close() || MTSimHost::Is_Terminal_Shutdown() || MainWindow == NULL) {
		return;
	}
	MTSimHost::ScopedModalLoopGuard sync_movie_modal_guard(!MTSimHost::Is_In_Main_Thread_Checkpoint());
#endif
	MovieHandle * movie = OwnerDraw_InitMovieHandle(name, HiddenSurface, NULL);
	if (movie != NULL) {
#ifdef RA2_MODERN_BUILD
		if (HiddenSurface != NULL) {
			HiddenSurface->Fill(0);
			Update_Visible_Surface(true, HiddenSurface);
		}
		if (Keyboard != NULL) {
			Keyboard->Clear();
		}
		Movie_Audio_Suspend();
		if (!MTSimHost::Has_Deferred_Close() && !MTSimHost::Is_Terminal_Shutdown() && MainWindow != NULL) {
			movie->Stop();
		}
		if (!MTSimHost::Is_Terminal_Shutdown() && MainWindow != NULL) {
			Movie_Audio_Resume();
			if (Keyboard != NULL) {
				Keyboard->Clear();
			}
		}
		delete movie;
#else
		HiddenSurface->Fill(0);
		Update_Visible_Surface(true, HiddenSurface);
		Keyboard->Clear();
		Movie_Audio_Suspend();
		movie->Stop();
		Movie_Audio_Resume();
		Keyboard->Clear();
		delete movie;
#endif
	}
}

// FUNCTION: GAMEMD 0x005BF260
void Play_Movie(VQType vq, ThemeType theme, bool clrscrn_after, bool stretch, bool clrscrn_before)
{
#ifdef RA2_MODERN_BUILD
	if (MTSimHost::Is_On_Sim_Thread()) {
		MTSimHost::Run_On_Main_Thread([=]() {
			Play_Movie(vq, theme, clrscrn_after, stretch, clrscrn_before);
		});
		return;
	}
	if (MTSimHost::Has_Deferred_Close() || MTSimHost::Is_Terminal_Shutdown() || MainWindow == NULL) {
		return;
	}
#endif
	if (vq >= 0 && vq < Movies.Count()) {
		bool active = TacticalActive;
		TacticalActive = false;
		Play_Movie(Movies[vq], THEME_NONE, clrscrn_after, stretch, clrscrn_before, false);
		TacticalActive = active;
	}
}

// FUNCTION: GAMEMD 0x005BF2B0
void __fastcall Play_Ingame_Movie(char const * name, bool loop)
{
#ifdef RA2_MODERN_BUILD
	if (MTSimHost::Is_On_Sim_Thread()) {
		MTSimHost::Run_On_Main_Thread([=]() { Play_Ingame_Movie(name, loop); });
		return;
	}
	if (MTSimHost::Has_Deferred_Close() || MTSimHost::Is_Terminal_Shutdown() || MainWindow == NULL) {
		return;
	}
#endif
	if (Session.Type == GAME_NORMAL) {
		MovieHandle * movie = OwnerDraw_InitMovieHandle(name, SidebarSurface, NULL);
		if (movie != NULL) {
			movie->SetPosition(Map.RadOffX - 3, Map.RadOffY - 1);
			movie->InitSubtitles(Ingame_Movie_Subtitle);
			movie->State = loop;
			IngameVQ.Add(movie);
		}
	}
}

// FUNCTION: GAMEMD 0x005BF360
void __fastcall Ingame_Movie_Subtitle(void * data)
{
	if (data != NULL) {
		Session.Messages.Add_Message(NULL, 0, ((wchar_t **)data)[5], 0, (TextPrintType)0x4046, ((int *)data)[1], false);
	}
}

// FUNCTION: GAMEMD 0x005BF390
void __fastcall Play_Ingame_Movie(VQType vq, bool loop)
{
#ifdef RA2_MODERN_BUILD
	if (MTSimHost::Is_On_Sim_Thread()) {
		MTSimHost::Run_On_Main_Thread([=]() { Play_Ingame_Movie(vq, loop); });
		return;
	}
	if (MTSimHost::Has_Deferred_Close() || MTSimHost::Is_Terminal_Shutdown() || MainWindow == NULL) {
		return;
	}
#endif
	if (vq >= 0 && vq < Movies.Count()) {
		char const * name = Movies[vq];
		if (Session.Type == GAME_NORMAL) {
			MovieHandle * movie = OwnerDraw_InitMovieHandle(name, SidebarSurface, NULL);
			if (movie != NULL) {
				movie->SetPosition(Map.RadOffX - 3, Map.RadOffY - 1);
				movie->InitSubtitles(Ingame_Movie_Subtitle);
				movie->State = loop;
				IngameVQ.Add(movie);
			}
		}
	}
}

// FUNCTION: GAMEMD 0x005BF450
void Stop_Ingame_Movie(void)
{
#ifdef RA2_MODERN_BUILD
	if (MTSimHost::Is_On_Sim_Thread()) {
		MTSimHost::Run_On_Main_Thread([]() { Stop_Ingame_Movie(); });
		return;
	}
#endif
	for (int i = 0; i < IngameVQ.Count(); i++) {
		if (IngameVQ[i] != NULL) {
			delete IngameVQ[i];
		}
	}
	IngameVQ.Clear();
	Movie_Audio_Resume();
}

// FUNCTION: GAMEMD 0x005BF500
void __fastcall Pause_Ingame_Movie(bool pause)
{
#ifdef RA2_MODERN_BUILD
	if (MTSimHost::Is_On_Sim_Thread()) {
		MTSimHost::Run_On_Main_Thread([=]() { Pause_Ingame_Movie(pause); });
		return;
	}
#endif
	if (IngameVQ.Count() > 0) {
		IngameVQ[0]->Pause(pause);
	}
}

// FUNCTION: GAMEMD 0x005BF520
bool Has_Ingame_Movies(void)
{
	return(IngameVQ.Count() > 0);
}

// FUNCTION: GAMEMD 0x005BF530
void Movie_Audio_Resume(void)
{
	if (GScreen_MovieAudioSuspended) {
		AudioStreamerUnlockAllStreams();
		AudioStreamerResumeAllStreams();
		AudioStreamerFadeInAllStreams();
#ifdef RA2_MODERN_BUILD
		AudioLevelAdjust(&AudioGroupAttribs1->VolumeLevel, 0x4000);
		AudioLevelAdjust(&AudioGroupAttribs2->VolumeLevel, 0x4000);
#else
		AudioLevelAdjust_Call(AudioGroupAttribs1, 0x4000);
		AudioLevelAdjust_Call(AudioGroupAttribs2, 0x4000);
#endif
		Theme_Resume();
		GScreen_MovieAudioSuspended = false;
	}
}

// FUNCTION: GAMEMD 0x005BF580
void Movie_Audio_Suspend(void)
{
	if (!GScreen_MovieAudioSuspended) {
		Theme_Suspend();
		AudioStreamerLockAllStreams();
		AudioStreamerPauseAllStreams();
#ifdef RA2_MODERN_BUILD
		AudioLevelAdjust(&AudioGroupAttribs1->VolumeLevel, 0x2000);
		AudioLevelAdjust(&AudioGroupAttribs2->VolumeLevel, 0x2000);
#else
		AudioLevelAdjust_Call(AudioGroupAttribs1, 0x2000);
		AudioLevelAdjust_Call(AudioGroupAttribs2, 0x2000);
#endif
		GScreen_MovieAudioSuspended = true;
	}
}
