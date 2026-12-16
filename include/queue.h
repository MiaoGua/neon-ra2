// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).
#pragma once

#include "mission.h"
#include "target.h"
#include "win.h"
#ifdef RA2_MODERN_BUILD
#include <deque>
#include <utility>
#endif

template<class T, int size>
class QueueClass
{
	public:

		const int Count;

		QueueClass(void);

		T & operator[](int);

		T & First(void);

		void Init(void);

		int Next(void);

		int Add(T const &);
		int Add(T const &, unsigned long timing);
#ifdef RA2_MODERN_BUILD
		bool Has_Overflow(void) const { return !Overflow.empty(); }
#endif

		int Add_Head(T const &);

		int Get_Head(void);
		int Get_Tail(void);
		T * Get_Array(void);
		unsigned long * Get_Timings(void);
		unsigned long & Timing(int);

	private:
		int Head;
		int Tail;

		T Array[size];

		unsigned long Timings[size];
#ifdef RA2_MODERN_BUILD
		std::deque<std::pair<T, unsigned long>> Overflow;
#endif
};

template<class T, int size>
inline QueueClass<T,size>::QueueClass(void) : Count(0)
{
	Init();
}

template<class T, int size>
inline void QueueClass<T,size>::Init(void)
{
	((int &)Count) = 0;
	Head = 0;
	Tail = 0;
#ifdef RA2_MODERN_BUILD
	Overflow.clear();
#endif
}

template<class T, int size>
inline int QueueClass<T,size>::Add(T const &q)
{
#ifdef RA2_MODERN_BUILD
	return Add(q, timeGetTime());
#else
	if (Count < size) {
		Array[Tail] = q;
		Timings[Tail] = timeGetTime();
		Tail = (Tail + 1) & (size-1);
		((int &)Count) = Count + 1;
		return(true);
	}
	return(false);
#endif
}

template<class T, int size>
inline int QueueClass<T,size>::Add(T const &q, unsigned long timing)
{
#ifdef RA2_MODERN_BUILD
	if (Count < size && Overflow.empty()) {
#else
	if (Count < size) {
#endif
		Array[Tail] = q;
		Timings[Tail] = timing;
		Tail = (Tail + 1) & (size-1);
		((int &)Count) = Count + 1;
		return(true);
	}
#ifdef RA2_MODERN_BUILD
	Overflow.emplace_back(q, timing);
	return(true);
#else
	return(false);
#endif
}

template<class T, int size>
inline int QueueClass<T,size>::Add_Head(T const &q)
{
	if (Count < size) {
		if (Head == 0) {
			Head = size - 1;
		} else {
			Head--;
		}
		Array[Head] = q;
		Timings[Head] = timeGetTime();
		((int &)Count) = Count + 1;
		return(true);
	}
	return(false);
}

template<class T, int size>
inline int QueueClass<T,size>::Next(void)
{
	if (Count) {
		Head = (Head + 1) & (size-1);
		((int &)Count) = Count - 1;
#ifdef RA2_MODERN_BUILD
		while (Count < size && !Overflow.empty()) {
			Array[Tail] = Overflow.front().first;
			Timings[Tail] = Overflow.front().second;
			Overflow.pop_front();
			Tail = (Tail + 1) & (size - 1);
			((int &)Count) = Count + 1;
		}
#endif
	}
	return(Count);
}

template<class T, int size>
inline T & QueueClass<T,size>::operator[](int index)
{
	return(Array[(Head + index) & (size-1)]);
}

template<class T, int size>
inline T & QueueClass<T,size>::First(void)
{
	return(Array[Head]);
}

template<class T, int size>
inline int QueueClass<T,size>::Get_Head(void)
{
	return(Head);
}

template<class T, int size>
inline int QueueClass<T,size>::Get_Tail(void)
{
	return(Tail);
}

template<class T, int size>
inline T * QueueClass<T,size>::Get_Array(void)
{
	return(Array);
}

template<class T, int size>
inline unsigned long * QueueClass<T,size>::Get_Timings(void)
{
	return(Timings);
}

template<class T, int size>
inline unsigned long & QueueClass<T,size>::Timing(int index)
{
	return(Timings[(Head + index) & (size-1)]);
}

bool Queue_Mission(TargetClass whom, MissionType mission, TargetClass & target, TargetClass & destination);
bool Queue_Mission(TargetClass whom, MissionType mission, TargetClass & target, TargetClass & destination, SpeedType speed, MPHType maxspeed);
bool Queue_Options(void);
bool Queue_PageUser(void);
bool Queue_Exit(void);
void Queue_AI(void);
void Add_CRC(unsigned int *crc, unsigned int val);

void Wait_For_End_Of_Queue(void);

class IPXAddressClass;
struct GlobalPacketType;
void Kick_Packet_Received(GlobalPacketType & packet, IPXAddressClass & address);

extern BasicTimerClass<SystemTimerClass> SentFrameSyncTimer;
extern int SentFrameSyncCount;
#ifdef RA2_MODERN_BUILD

void Compute_Game_CRC(void);
void __fastcall Schedule_Event_At_Head(EventClass * event);
#endif
