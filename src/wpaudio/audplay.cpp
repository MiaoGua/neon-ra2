// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#ifdef RA2_MODERN_BUILD
#include "audstrm.h"
#include "audchan.h"
#include "auddsnd.h"
#endif
#include <string.h>
#include "always.h"
#include "wwfile.h"
#include "rawfile.h"
#include "ccfile.h"
#include "audplay.h"
#include "audlist.h"
#include "audlock.h"
#include "audlevel.h"
#include "audattr.h"
#include "audsvc.h"
#include "audsrc.h"
#ifdef RA2_MODERN_BUILD
#include <condition_variable>
#include <intrin.h>
#include <mutex>
#endif

#define AS_PLAYING 0x01
#define AS_PAUSED 0x02
#define AS_FILL 0x04

#define STM_FAIL 0
#define STM_EOF 2

void Call_Back(void);
#ifdef RA2_MODERN_BUILD
namespace Game { extern thread_local bool IsReadingAudioFile; }


#else
struct Game { static bool IsReadingAudioFile; };

struct StmBlock
{
	unsigned reserved;
	char * Data;
	int Bytes;
};

struct StmStream;
struct StmBuffer;
#endif

#ifndef RA2_MODERN_BUILD
struct AudioChannel
{
	ListNode nd;
	int Type;
	AudioAttribs ChannelAttribs;
	AudioAttribs * SfxAttribs;
	AudioAttribs * GroupAttribs;
	AudioAttribs * CompAttribs;
	AudioAttribs * FadeAttribs;
	char padA0[0x10];
	int (__fastcall * CB_NextFrame)(AudioChannel * chan);
	char padB4[4];
	int (__fastcall * CB_SampleDone)(AudioChannel * chan);
	int (__fastcall * CB_Stop)(AudioChannel * chan);
	void * Data;
	char padC4[0xac];
	char * frameData;
	int bytesInFrame;
	int bytesRemaining;
	char pad17C[0x2c];
	TimeStamp frameTime;
	TimeStamp bufferTime;
};
#endif

struct AudioStreamer
{
	ListNode nd;
	int flags;
	AudioDevice * device;
	AudioChannel * channel;
	TimeStamp buffering;
	TimeStamp end_time_stamp;
	TimeStamp start_time_stamp;
#ifdef RA2_MODERN_BUILD
	STM_STREAM * stream;
	STM_ACCESS * in;
	STM_ACCESS * out;
#else
	StmStream * stream;
	StmBlock * in;
	StmBlock * out;
#endif
	AudioSample sample;
	AudioFormat format;
	FileClass * file;
	Lock pause;
	int unused84;
	Lock lock;
	int unused8C;
	int pending_bytes;
	int total_bytes;
	int data_start;
	int bytes_left;
	int frame_size;
	char stream_name[80];
#ifdef RA2_MODERN_BUILD
	CRITICAL_SECTION ioLock;
	int activeFillers;
	volatile long destroying;
#endif
};

struct StreamThread
{
	volatile int quit;
	volatile int count;
	volatile int done;
	int unusedC;
	volatile TimeStamp interval;
	volatile int running;
	int unused1C;
	AudioServiceInfo info;
};

AudioChannel * __fastcall AudioDeviceReserveChannel(AudioDevice * dev, int newType);
void __fastcall AudioChannelRelease(AudioChannel * chan);
void __fastcall AudioChannelStop(AudioChannel * chan);
void __fastcall AudioChannelPause(AudioChannel * chan);
void __fastcall AudioChannelResume(AudioChannel * chan);
int __fastcall AudioChannelStart(AudioChannel * chan);
void __fastcall AudioChannelSetSample(AudioChannel * chan, AudioSample * sample);

#ifndef RA2_MODERN_BUILD
StmStream * STM_StreamCreate_Call(void);
void __fastcall STM_StreamDestroy_Call(StmStream * stream);
void __fastcall STM_StreamDestroyBuffers_Call(StmStream * stream);
void __fastcall STM_StreamReset_Call(StmStream * stream);
void __fastcall STM_StreamAddSBuffer_Call(StmStream * stream, StmBuffer * buffer);
StmBlock * __fastcall STM_StreamAcquireAccess_Call(StmStream * stream, int id);
unsigned __fastcall STM_StreamTotalBytes_Call(StmStream * stream);
StmBuffer * __fastcall STM_SBufferCreate_Call(unsigned size, int flags);
void __fastcall STM_AccessRelease_Call(StmBlock * access);
int __fastcall STM_AccessFileTransfer_Call(StmBlock * access, FileClass * file, int bytes, int * transfered);
void __fastcall STM_AccessAdvance_Call(StmBlock * access, int bytes);
void __fastcall STM_AccessGetBlock_Call(StmBlock * access);
#endif
void __cdecl DebugString(const char * format, ...);

static DWORD WINAPI streamerThread(void * data);
static int __fastcall streamNextFrame(AudioChannel * channel);
static int __fastcall streamSampleDone(AudioChannel * channel);
static int __fastcall streamStop(AudioChannel * channel);

static StreamThread thread;
static HANDLE threadHandle;
static DWORD threadId;
#ifdef RA2_MODERN_BUILD
// Lock order: streamLifecycleLock -> streamLock -> AudioStreamer::ioLock -> AudioServiceGuard.
// Never hold AudioServiceGuard across file I/O or acquire stream locks under AudioServiceGuard.
static std::recursive_mutex streamLock;
static std::mutex streamLifecycleLock;
static std::condition_variable_any streamDestroyCv;
#else
static CRITICAL_SECTION streamLock;
#endif
static ListHead streams;
static int initialized;
static int threadCreated;

#ifdef RA2_MODERN_BUILD
class StreamIoGuard
{
public:
	explicit StreamIoGuard(CRITICAL_SECTION & cs) : lock(cs) { EnterCriticalSection(&lock); }
	~StreamIoGuard() { LeaveCriticalSection(&lock); }
	StreamIoGuard(StreamIoGuard const &) = delete;
	StreamIoGuard & operator=(StreamIoGuard const &) = delete;
private:
	CRITICAL_SECTION & lock;
};

class AudioFileReadGuard
{
public:
	AudioFileReadGuard() : previous(Game::IsReadingAudioFile) { Game::IsReadingAudioFile = true; }
	~AudioFileReadGuard() { Game::IsReadingAudioFile = previous; }
private:
	bool previous;
};

static bool streamNeedsFill(AudioStreamer * as)
{
	AudioServiceGuard guard;
	return (as->flags & AS_FILL) != 0;
}

static inline bool isStreamerDestroying(AudioStreamer const * as)
{
	return !as || _InterlockedCompareExchange(const_cast<volatile long *>(&as->destroying), 0, 0) != 0;
}

bool __fastcall AudioStreamerIsLocked(AudioStreamer const * as)
{
	return !as || isStreamerDestroying(as) || Locked(&as->lock);
}

bool __fastcall AudioStreamerIsBusy(AudioStreamer * as)
{
	if (!as || isStreamerDestroying(as) || Locked(&as->lock)) {
		return true;
	}
	if (!TryEnterCriticalSection(&as->ioLock)) {
		return true;
	}
	bool busy = isStreamerDestroying(as);
	if (!busy) {
		AudioServiceGuard guard;
		busy = (as->flags & AS_PLAYING) != 0;
	}
	LeaveCriticalSection(&as->ioLock);
	return busy;
}

#endif
#define max(a, b) (((a) > (b)) ? (a) : (b))

static __forceinline int recalcBuffering(AudioStreamer * as, TimeStamp buffering, AudioFormat * format)
{
	unsigned size;
#ifdef RA2_MODERN_BUILD
	STM_STREAM * stm;
	STM_SBUFFER * buffer;
#else
	StmStream * stm;
	StmBuffer * buffer;
#endif

	stm = as->stream;
	size = AudioFormatBytes(format, buffering);
	as->frame_size = AudioFormatBytes(format, as->channel->frameTime * 2);
#ifdef RA2_MODERN_BUILD
	if (size == 0 || as->frame_size <= 0) {
		return 0;
	}
	if (STM_StreamTotalBytes(stm) != static_cast<int>(size)) {
		STM_StreamDestroyBuffers(stm);
		buffer = STM_SBufferCreate(size, 0);
#else
	if (STM_StreamTotalBytes_Call(stm) != size) {
		STM_StreamDestroyBuffers_Call(stm);
		buffer = STM_SBufferCreate_Call(size, 0);
#endif
		if (buffer) {
#ifdef RA2_MODERN_BUILD
			STM_StreamAddSBuffer(stm, buffer);
#else
			STM_StreamAddSBuffer_Call(stm, buffer);
#endif
		}
	}
#ifdef RA2_MODERN_BUILD
	return STM_StreamTotalBytes(stm) == size;
#else
	return STM_StreamTotalBytes_Call(stm) == size;
#endif
}

static int streamFill(AudioStreamer * as, TimeStamp amount)
{
	int bytes;
	int transfered;
	int result;

#ifndef RA2_MODERN_BUILD
	EnterCriticalSection(&streamLock);
#endif
	if (amount) {
		bytes = AudioFormatBytes(&as->format, amount);
		if (bytes > as->bytes_left) {
			bytes = as->bytes_left;
		}
	} else {
		bytes = as->bytes_left;
	}
#ifdef RA2_MODERN_BUILD
	AudioFileReadGuard reading;
#else
	Game::IsReadingAudioFile = true;
#endif
#ifdef RA2_MODERN_BUILD
	result = STM_AccessFileTransfer(as->in, as->file, bytes, &transfered);
#else
	result = STM_AccessFileTransfer_Call(as->in, as->file, bytes, &transfered);
#endif
#ifndef RA2_MODERN_BUILD
	Game::IsReadingAudioFile = false;
#endif
	as->bytes_left -= transfered;
	if (as->bytes_left <= 0 || result == STM_EOF || result == STM_FAIL) {
#ifdef RA2_MODERN_BUILD
		AudioServiceGuard guard;
#endif
		as->flags &= ~AS_FILL;
	}
#ifndef RA2_MODERN_BUILD
	LeaveCriticalSection(&streamLock);
#endif
	return transfered;
}

static void streamStopChannel(AudioStreamer * as)
{
#ifdef RA2_MODERN_BUILD
	if (!as) {
		return;
	}
	StreamIoGuard io(as->ioLock);
#endif
	if (NotLocked(&as->lock) && as->channel) {
#ifndef RA2_MODERN_BUILD
		EnterCriticalSection(&streamLock);
#endif
		AudioChannelStop(as->channel);
#ifndef RA2_MODERN_BUILD
		LeaveCriticalSection(&streamLock);
#endif
	}
}

// FUNCTION: GAMEMD 0x00407550
int AudioStreamerInit(void)
{
#ifdef RA2_MODERN_BUILD
	std::lock_guard lifecycle(streamLifecycleLock);
	std::lock_guard stream(streamLock);
	if (initialized) return 1;
#endif
	char buffer[1024];

	ListInit(&streams);
#ifndef RA2_MODERN_BUILD
	InitializeCriticalSection(&streamLock);
#endif
	thread.quit = 0;
	thread.done = 0;
	thread.running = 0;
	thread.interval = 1000;
	thread.count = 0;
	AudioServiceInfoInit(&thread.info);
	AudioServiceSetInterval(&thread.info, thread.interval);
	AudioServiceSetMustServiceInterval(&thread.info, thread.interval * 4);
	AudioServiceSetResetInterval(&thread.info, thread.interval * 4);
#ifdef RA2_MODERN_BUILD
	threadHandle = CreateThread(NULL, 0, (LPTHREAD_START_ROUTINE)streamerThread, &thread, 0, &threadId);
#else
	threadHandle = CreateThread(NULL, 0x1000, (LPTHREAD_START_ROUTINE)streamerThread, &thread, 0, &threadId);
#endif
	if (!threadHandle) {
		return 0;
	}
#ifdef RA2_MODERN_BUILD
	if (!SetThreadPriority(threadHandle, THREAD_PRIORITY_ABOVE_NORMAL)) {
#else
	if (!SetThreadPriority(threadHandle, THREAD_PRIORITY_HIGHEST)) {
#endif
		FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM, NULL, GetLastError(), 0, buffer, sizeof(buffer), NULL);
		DebugString("Unable to change the priority of the Streamer Thread - %s\n", buffer);
	}
	threadCreated = 1;
	initialized = 1;
	return 1;
}

// FUNCTION: GAMEMD 0x00407680
static DWORD WINAPI streamerThread(void * data)
{
	StreamThread * t = (StreamThread *)data;
	AudioStreamer * as;

#ifdef RA2_MODERN_BUILD
	_InterlockedExchange(reinterpret_cast<volatile long *>(&t->running), 1);
	_InterlockedExchange(reinterpret_cast<volatile long *>(&t->done), 0);
	while (!_InterlockedCompareExchange(reinterpret_cast<volatile long *>(&t->quit), 0, 0)) {
		AudioServicePerform(&t->info, AudioGetTime());
		{
			as = nullptr;
			{
				std::lock_guard stream(streamLock);
				if (!initialized) break;
				for (ListNode * node = ListFirstItem(&streams); node; node = ListNextItem(node)) {
					auto * candidate = reinterpret_cast<AudioStreamer *>(node);
					if (!isStreamerDestroying(candidate)) {
						candidate->activeFillers++;
						as = candidate;
						break;
					}
				}
			}
			while (as) {
				if (!_InterlockedCompareExchange(reinterpret_cast<volatile long *>(&t->quit), 0, 0)) {
					if (TryEnterCriticalSection(&as->ioLock)) {
						if (!isStreamerDestroying(as) && streamNeedsFill(as)) {
							streamFill(as, 0);
						}
						LeaveCriticalSection(&as->ioLock);
					}
				}
				AudioStreamer * next = nullptr;
				{
					std::lock_guard stream(streamLock);
					if (initialized && !_InterlockedCompareExchange(reinterpret_cast<volatile long *>(&t->quit), 0, 0)) {
						for (ListNode * node = ListNextItem(&as->nd); node; node = ListNextItem(node)) {
							auto * candidate = reinterpret_cast<AudioStreamer *>(node);
							if (!isStreamerDestroying(candidate)) {
								candidate->activeFillers++;
								next = candidate;
								break;
							}
						}
					}
					if (--as->activeFillers == 0 && isStreamerDestroying(as)) {
						streamDestroyCv.notify_all();
					}
				}
				as = next;
			}
		}
		DWORD remaining = (DWORD)t->interval;
		while (remaining > 0 && !_InterlockedCompareExchange(reinterpret_cast<volatile long *>(&t->quit), 0, 0)) {
			DWORD step = (remaining > 50U) ? 50U : remaining;
			Sleep(step);
			remaining -= step;
		}
		t->count++;
	}
	_InterlockedExchange(reinterpret_cast<volatile long *>(&t->done), 1);
	return 0;
#else
	t->running = 1;
	t->done = 0;
	while (!t->quit) {
		AudioServicePerform(&t->info, AudioGetTime());
		EnterCriticalSection(&streamLock);
		for (as = (AudioStreamer *)ListFirstItem(&streams); as; as = (AudioStreamer *)ListNextItem(&as->nd)) {
			if (as->flags & AS_FILL) {
				streamFill(as, 0);
			}
		}
		LeaveCriticalSection(&streamLock);
		Sleep((DWORD)t->interval);
		t->count++;
	}
	t->done = 1;
	return 0;
#endif
}

// FUNCTION: GAMEMD 0x00407780
void AudioStreamerDeinit(void)
{
	AudioStreamer * as;

#ifdef RA2_MODERN_BUILD
	std::lock_guard lifecycle(streamLifecycleLock);
	{
		std::lock_guard stream(streamLock);
		if (!initialized) return;
		initialized = 0;
	}
#else
	if (!initialized) {
		return;
	}
#endif
	if (threadCreated) {
#ifdef RA2_MODERN_BUILD
		_InterlockedExchange(reinterpret_cast<volatile long *>(&thread.quit), 1);
		WaitForSingleObject(threadHandle, INFINITE);
		CloseHandle(threadHandle);
		threadHandle = NULL;
		threadCreated = 0;
#else
		thread.quit = 1;
		while (!thread.done) {
			Sleep(0);
		}
		WaitForSingleObject(threadHandle, 5000);
		CloseHandle(threadHandle);
		threadCreated = 0;
#endif
	}
#ifdef RA2_MODERN_BUILD
	for (;;) {
		as = nullptr;
		{
			std::lock_guard stream(streamLock);
			as = (AudioStreamer *)ListFirstItem(&streams);
		}
		if (!as) {
			break;
		}
		streamStopChannel(as);
		AudioStreamerDestroy(as);
	}
#else
	while ((as = (AudioStreamer *)ListFirstItem(&streams))) {
		streamStopChannel(as);
		AudioStreamerDestroy(as);
	}
#endif
#ifndef RA2_MODERN_BUILD
	DeleteCriticalSection(&streamLock);
	initialized = 0;
#endif
}

// FUNCTION: GAMEMD 0x00407860
AudioStreamer * __fastcall AudioStreamerCreate(AudioDevice * dev, TimeStamp buffering)
{
#ifdef RA2_MODERN_BUILD
	{
		std::lock_guard stream(streamLock);
		if (!initialized) return NULL;
	}
#endif
	AudioStreamer * as;

	if (!dev) {
		return NULL;
	}
	if (buffering <= 0 || buffering < SECONDS(7)) {
		buffering = SECONDS(7);
	}
	as = (AudioStreamer *)operator new(sizeof(AudioStreamer));
	memset(as, 0, sizeof(AudioStreamer));
#ifdef RA2_MODERN_BUILD
	InitializeCriticalSection(&as->ioLock);
#endif
	ListNodeInit(&as->nd);
	as->device = dev;
#ifdef RA2_MODERN_BUILD
	{
		AudioServiceGuard guard;
#endif
	as->channel = AudioDeviceReserveChannel(dev, 0x1000);
#ifdef RA2_MODERN_BUILD
	if (!as->channel) {
		goto error;
	}
#endif
	as->channel->GroupAttribs = NULL;
	as->channel->SfxAttribs = NULL;
	as->channel->CompAttribs = NULL;
	as->channel->FadeAttribs = NULL;
	as->buffering = buffering;
	AudioSampleInit(&as->sample);
	AudioFormatInit(&as->format);
	LockInit(&as->pause);
	LockInit(&as->lock);
	strcpy(as->stream_name, "Audio Stream");
	if (!as->channel) {
		goto error;
	}
	as->channel->Data = as;
	as->channel->CB_NextFrame = streamNextFrame;
	as->channel->CB_SampleDone = streamSampleDone;
	as->channel->CB_Stop = streamStop;
#ifdef RA2_MODERN_BUILD
	}
	as->stream = STM_StreamCreate();
#else
	as->stream = STM_StreamCreate_Call();
#endif
	if (!as->stream) {
		goto error;
	}
#ifdef RA2_MODERN_BUILD
	{
		std::lock_guard stream(streamLock);
		if (!initialized) {
			goto error;
		}
		ListNodeAppend(&streams, &as->nd);
	}
#else
	EnterCriticalSection(&streamLock);
	ListNodeAppend(&streams, &as->nd);
	LeaveCriticalSection(&streamLock);
#endif
	return as;
error:
	AudioStreamerDestroy(as);
	return NULL;
}

// FUNCTION: GAMEMD 0x004079C0
static int __fastcall streamNextFrame(AudioChannel * channel)
{
	AudioStreamer * as = (AudioStreamer *)channel->Data;

#ifdef RA2_MODERN_BUILD
	STM_AccessAdvance(as->out, as->pending_bytes);
	STM_AccessGetBlock(as->out);
	if (as->frame_size > as->out->Block.Bytes) {
		as->pending_bytes = as->out->Block.Bytes;
#else
	STM_AccessAdvance_Call(as->out, as->pending_bytes);
	STM_AccessGetBlock_Call(as->out);
	if (as->frame_size > as->out->Bytes) {
		as->pending_bytes = as->out->Bytes;
#endif
	} else {
		as->pending_bytes = as->frame_size;
	}
	channel->bytesInFrame = as->pending_bytes;
	channel->bytesRemaining = channel->bytesInFrame;
#ifdef RA2_MODERN_BUILD
	channel->frameData = reinterpret_cast<char *>(as->out->Block.Data);
#else
	channel->frameData = as->out->Data;
#endif
	return 0;
}

// FUNCTION: GAMEMD 0x00407A30
static int __fastcall streamSampleDone(AudioChannel * channel)
{
	AudioStreamer * as = (AudioStreamer *)channel->Data;

	if (as->flags & (AS_PLAYING | AS_PAUSED)) {
		as->end_time_stamp = AudioGetTime();
	}
	as->flags &= ~(AS_PLAYING | AS_PAUSED | AS_FILL);
	LockInit(&as->pause);
	return 0;
}

// FUNCTION: GAMEMD 0x00407A60
static int __fastcall streamStop(AudioChannel * channel)
{
	AudioStreamer * as = (AudioStreamer *)channel->Data;

	if (as->flags & (AS_PLAYING | AS_PAUSED)) {
		as->end_time_stamp = AudioGetTime();
	}
	as->flags &= ~(AS_PLAYING | AS_PAUSED | AS_FILL);
	LockInit(&as->pause);
	return 0;
}

// FUNCTION: GAMEMD 0x00407A90
void __fastcall AudioStreamerDestroy(AudioStreamer * as)
{
#ifdef RA2_MODERN_BUILD
	if (!as) {
		return;
	}
	{
		std::unique_lock stream(streamLock);
		_InterlockedExchange(&as->destroying, 1);
		streamDestroyCv.wait(stream, [&] { return as->activeFillers == 0; });
		if (as->nd.prev != &as->nd) {
			ListNodeRemove(&as->nd);
		}
	}
	{
		StreamIoGuard io(as->ioLock);
		if (as->channel) {
			AudioChannelStop(as->channel);
		}
		if (as->in) {
			STM_AccessRelease(as->in);
			as->in = NULL;
		}
		if (as->out) {
			STM_AccessRelease(as->out);
			as->out = NULL;
		}
		if (as->stream) {
			STM_StreamDestroy(as->stream);
			as->stream = NULL;
		}
		if (as->channel) {
			AudioChannelRelease(as->channel);
			as->channel = NULL;
		}
		if (as->file) {
			delete as->file;
			as->file = NULL;
		}
	}
	DeleteCriticalSection(&as->ioLock);
	operator delete(as);
#else
	if (as->nd.prev != &as->nd) {
#ifndef RA2_MODERN_BUILD
		EnterCriticalSection(&streamLock);
#endif
		ListNodeRemove(&as->nd);
#ifndef RA2_MODERN_BUILD
		LeaveCriticalSection(&streamLock);
#endif
	}
#ifdef RA2_MODERN_BUILD
	if (as->channel) AudioChannelStop(as->channel);
#else
	streamStopChannel(as);
#endif
	if (as->in) {
#ifdef RA2_MODERN_BUILD
		STM_AccessRelease(as->in);
#else
		STM_AccessRelease_Call(as->in);
#endif
		as->in = NULL;
	}
	if (as->out) {
#ifdef RA2_MODERN_BUILD
		STM_AccessRelease(as->out);
#else
		STM_AccessRelease_Call(as->out);
#endif
		as->out = NULL;
	}
	if (as->stream) {
#ifdef RA2_MODERN_BUILD
		STM_StreamDestroy(as->stream);
#else
		STM_StreamDestroy_Call(as->stream);
#endif
	}
	if (as->channel) {
		AudioChannelRelease(as->channel);
	}
	if (as->file) {
		delete as->file;
	}
	operator delete(as);
#endif
}

// FUNCTION: GAMEMD 0x00407B40
void __fastcall AudioStreamerSetAttribs(AudioStreamer * as, AudioAttribs * attribs)
{
#ifdef RA2_MODERN_BUILD
	if (!as || !as->channel) {
		return;
	}
	AudioServiceGuard guard;
#endif
	as->channel->GroupAttribs = attribs;
}

// FUNCTION: GAMEMD 0x00407B50
void __fastcall AudioStreamerSetFadeAttribs(AudioStreamer * as, AudioAttribs * attribs)
{
#ifdef RA2_MODERN_BUILD
	if (!as || !as->channel) {
		return;
	}
	AudioServiceGuard guard;
#endif
	as->channel->FadeAttribs = attribs;
}

// FUNCTION: GAMEMD 0x00407B60
int __fastcall AudioStreamerPlayWAV(AudioStreamer * as, const char * filename, int flag)
{
#ifdef RA2_MODERN_BUILD
	if (!as || !filename || !as->channel) {
		return 0;
	}
	StreamIoGuard io(as->ioLock);
	if (isStreamerDestroying(as)) {
		return 0;
	}
#endif
	TimeStamp time;
	TimeStamp buf;

	if (Locked(&as->lock)) {
		return 0;
	}
#ifdef RA2_MODERN_BUILD
	AudioChannelStop(as->channel);
#else
	streamStopChannel(as);
#endif
	if (as->file) {
		delete as->file;
		as->file = NULL;
	}
	if (!flag) {
		as->file = new RawFileClass(filename);
		if (as->file && !as->file->Is_Available(0)) {
			delete as->file;
			as->file = NULL;
		}
	}
	if (!as->file) {
		as->file = new CCFileClass(filename);
	}
	if (!as->file) {
		goto error;
	}
	if (!as->file->Is_Available(0) || !as->file->Open(FileClass::READ)) {
		delete as->file;
		as->file = NULL;
		goto error;
	}
	as->file->SkipCDCheck = true;
	if (!AudioFormatReadWaveFile(as->file, &as->format, &as->total_bytes)) {
		goto error;
	}
	as->bytes_left = as->total_bytes;
	as->data_start = as->file->Seek(0, SEEK_CUR);
	if (as->in) {
#ifdef RA2_MODERN_BUILD
		STM_AccessRelease(as->in);
#else
		STM_AccessRelease_Call(as->in);
#endif
		as->in = NULL;
	}
	if (as->out) {
#ifdef RA2_MODERN_BUILD
		STM_AccessRelease(as->out);
#else
		STM_AccessRelease_Call(as->out);
#endif
		as->out = NULL;
	}
	if (!recalcBuffering(as, as->buffering, &as->format)) {
		goto cleanup;
	}
#ifdef RA2_MODERN_BUILD
	STM_StreamReset(as->stream);
	as->in = STM_StreamAcquireAccess(as->stream, 0);
	as->out = STM_StreamAcquireAccess(as->stream, 1);
#else
	STM_StreamReset_Call(as->stream);
	as->in = STM_StreamAcquireAccess_Call(as->stream, 0);
	as->out = STM_StreamAcquireAccess_Call(as->stream, 1);
#endif
	if (!as->in || !as->out) {
		goto cleanup;
	}
	buf = as->channel->bufferTime * 2;
	time = max(buf, thread.interval * 4);
	time = max(time, (TimeStamp)SECONDS(4));
	if (!streamFill(as, time)) {
		goto cleanup;
	}
#ifdef RA2_MODERN_BUILD
	{
		AudioServiceGuard guard;
	STM_AccessGetBlock(as->out);
	as->sample.Data = reinterpret_cast<char *>(as->out->Block.Data);
#else
	STM_AccessGetBlock_Call(as->out);
	as->sample.Data = as->out->Data;
#endif
	as->sample.Bytes = AudioFormatBytes(&as->format, as->channel->frameTime);
#ifdef RA2_MODERN_BUILD
	if (as->sample.Bytes > as->out->Block.Bytes) {
		as->sample.Bytes = as->out->Block.Bytes;
#else
	if (as->sample.Bytes > as->out->Bytes) {
		as->sample.Bytes = as->out->Bytes;
#endif
	}
	as->sample.Format = &as->format;
	as->pending_bytes = as->sample.Bytes;
	AudioLevelSet(&as->channel->ChannelAttribs.VolumeLevel, AUDIO_VOLUME_MAX);
	AudioChannelSetSample(as->channel, &as->sample);
	as->flags |= AS_PLAYING;
	if (AudioChannelStart(as->channel)) {
		as->flags &= ~AS_PLAYING;
#ifdef RA2_MODERN_BUILD
		STM_AccessRelease(as->in);
#else
		STM_AccessRelease_Call(as->in);
#endif
		as->in = NULL;
#ifdef RA2_MODERN_BUILD
		STM_AccessRelease(as->out);
#else
		STM_AccessRelease_Call(as->out);
#endif
		as->out = NULL;
		goto cleanup;
	}
	as->start_time_stamp = AudioGetTime();
	as->end_time_stamp = as->start_time_stamp;
	as->flags |= AS_FILL;
#ifdef RA2_MODERN_BUILD
	}
#endif
	return 1;
cleanup:
error:
	if (as->in) {
#ifdef RA2_MODERN_BUILD
		STM_AccessRelease(as->in);
#else
		STM_AccessRelease_Call(as->in);
#endif
		as->in = NULL;
	}
	if (as->out) {
#ifdef RA2_MODERN_BUILD
		STM_AccessRelease(as->out);
#else
		STM_AccessRelease_Call(as->out);
#endif
		as->out = NULL;
	}
#ifdef RA2_MODERN_BUILD
	if (as->file) {
		delete as->file;
		as->file = NULL;
	}
#endif
	return 0;
}

// FUNCTION: GAMEMD 0x00407F40
void __fastcall AudioStreamerStop(AudioStreamer * as)
{
	streamStopChannel(as);
}

// FUNCTION: GAMEMD 0x00407F80
void __fastcall AudioStreamerLock(AudioStreamer * as)
{
#ifdef RA2_MODERN_BUILD
	if (!as) {
		return;
	}
#endif
	LockAcquire(&as->lock);
}

// FUNCTION: GAMEMD 0x00407F90
void __fastcall AudioStreamerUnlock(AudioStreamer * as)
{
#ifdef RA2_MODERN_BUILD
	if (!as) {
		return;
	}
#endif
	LockRelease(&as->lock);
}

// FUNCTION: GAMEMD 0x00407FB0
void __fastcall AudioStreamerPause(AudioStreamer * as)
{
#ifdef RA2_MODERN_BUILD
	if (!as) {
		return;
	}
	StreamIoGuard io(as->ioLock);
	AudioServiceGuard guard;
#endif
	if (NotLocked(&as->pause) && as->channel) {
#ifndef RA2_MODERN_BUILD
		EnterCriticalSection(&streamLock);
#endif
		AudioChannelPause(as->channel);
		if (as->flags & AS_PLAYING) {
			as->flags = (as->flags & ~AS_PLAYING) | AS_PAUSED;
		}
#ifndef RA2_MODERN_BUILD
		LeaveCriticalSection(&streamLock);
#endif
	}
	LockAcquire(&as->pause);
}

// FUNCTION: GAMEMD 0x00408000
void __fastcall AudioStreamerResume(AudioStreamer * as)
{
#ifdef RA2_MODERN_BUILD
	if (!as) {
		return;
	}
	StreamIoGuard io(as->ioLock);
	AudioServiceGuard guard;
#endif
	if (Locked(&as->pause)) {
		LockRelease(&as->pause);
		if (NotLocked(&as->pause) && as->channel) {
#ifndef RA2_MODERN_BUILD
			EnterCriticalSection(&streamLock);
#endif
			if (as->flags & AS_PAUSED) {
				as->flags = (as->flags & ~AS_PAUSED) | AS_PLAYING;
			}
			AudioChannelResume(as->channel);
#ifndef RA2_MODERN_BUILD
			LeaveCriticalSection(&streamLock);
#endif
		}
	}
}

// FUNCTION: GAMEMD 0x00408070
int __fastcall AudioStreamerIsPlaying(AudioStreamer * as)
{
#ifdef RA2_MODERN_BUILD
	if (!as) {
		return 0;
	}
	AudioServiceGuard guard;
#endif
	return as->flags & AS_PLAYING;
}

// FUNCTION: GAMEMD 0x00408080
void __fastcall AudioStreamerSetName(AudioStreamer * as, const char * name)
{
#ifdef RA2_MODERN_BUILD
	if (!as || !name) {
		return;
	}
#endif
	strncpy(as->stream_name, name, sizeof(as->stream_name));
	as->stream_name[sizeof(as->stream_name) - 1] = 0;
}

// FUNCTION: GAMEMD 0x004080A0
const char * __fastcall AudioStreamerName(AudioStreamer * as)
{
#ifdef RA2_MODERN_BUILD
	if (!as) {
		return "";
	}
#endif
	return as->stream_name;
}

// FUNCTION: GAMEMD 0x004080B0
void __fastcall AudioStreamerFadeIn(AudioStreamer * as)
{
#ifdef RA2_MODERN_BUILD
	if (!as || !as->channel) {
		return;
	}
	AudioServiceGuard guard;
#endif
	AudioLevelAdjust(&as->channel->ChannelAttribs.VolumeLevel, AUDIO_VOLUME_MAX);
}

// FUNCTION: GAMEMD 0x004080C0
void __fastcall AudioStreamerFadeOut(AudioStreamer * as)
{
#ifdef RA2_MODERN_BUILD
	if (!as || !as->channel) {
		return;
	}
	AudioServiceGuard guard;
#endif
	AudioLevelAdjust(&as->channel->ChannelAttribs.VolumeLevel, 0);
}

// FUNCTION: GAMEMD 0x004080D0
int __fastcall AudioStreamerIsFading(AudioStreamer * as)
{
#ifdef RA2_MODERN_BUILD
	if (!as || !as->channel) {
		return 0;
	}
	AudioServiceGuard guard;
#endif
	return (as->flags & AS_PLAYING) && as->channel->ChannelAttribs.VolumeLevel.level != as->channel->ChannelAttribs.VolumeLevel.newLevel;
}

// FUNCTION: GAMEMD 0x004080F0
void __fastcall AudioStreamerWaitForFade(AudioStreamer * as)
{
#ifdef RA2_MODERN_BUILD
	if (!as || !as->channel) {
		return;
	}
	TimeStamp duration;
	{
		AudioServiceGuard guard;
		duration = as->channel->ChannelAttribs.VolumeLevel.duration;
	}
	TimeStamp time_out = AudioGetTime() + duration;

	while (AudioStreamerIsFading(as) && AudioGetTime() < time_out) {
		Call_Back();
	}
#else
	TimeStamp time_out = AudioGetTime() + as->channel->ChannelAttribs.VolumeLevel.duration;

	while (AudioStreamerIsFading(as) && AudioGetTime() < time_out) {
		Call_Back();
	}
#endif
}

// FUNCTION: GAMEMD 0x00408140
TimeStamp __fastcall AudioStreamerEndTimeStamp(AudioStreamer * as)
{
#ifdef RA2_MODERN_BUILD
	if (!as) {
		return 0;
	}
	AudioServiceGuard guard;
#endif
	return as->end_time_stamp;
}

// FUNCTION: GAMEMD 0x00408150
void AudioStreamerStarve(void)
{
#ifdef RA2_MODERN_BUILD
	std::lock_guard stream(streamLock);
	AudioServiceGuard guard;
#endif
	AudioStreamer * as;

	if (!initialized) {
		return;
	}
	as = (AudioStreamer *)ListFirstItem(&streams);
#ifndef RA2_MODERN_BUILD
	EnterCriticalSection(&streamLock);
#endif
	while (as) {
		as->flags &= ~AS_FILL;
		as = (AudioStreamer *)ListNextItem(&as->nd);
	}
#ifndef RA2_MODERN_BUILD
	LeaveCriticalSection(&streamLock);
#endif
}

// FUNCTION: GAMEMD 0x004081A0
void AudioStreamerStopAllStreams(void)
{
#ifdef RA2_MODERN_BUILD
	std::lock_guard stream(streamLock);
#endif
	AudioStreamer * as;

	if (!initialized) {
		return;
	}
	as = (AudioStreamer *)ListFirstItem(&streams);
	while (as) {
		streamStopChannel(as);
		as = (AudioStreamer *)ListNextItem(&as->nd);
	}
}

// FUNCTION: GAMEMD 0x00408200
void AudioStreamerLockAllStreams(void)
{
#ifdef RA2_MODERN_BUILD
	std::lock_guard stream(streamLock);
#endif
	AudioStreamer * as;

	if (!initialized) {
		return;
	}
	as = (AudioStreamer *)ListFirstItem(&streams);
	while (as) {
		LockAcquire(&as->lock);
		as = (AudioStreamer *)ListNextItem(&as->nd);
	}
}

// FUNCTION: GAMEMD 0x00408230
void AudioStreamerUnlockAllStreams(void)
{
#ifdef RA2_MODERN_BUILD
	std::lock_guard stream(streamLock);
#endif
	AudioStreamer * as;

	if (!initialized) {
		return;
	}
	as = (AudioStreamer *)ListFirstItem(&streams);
	while (as) {
		LockRelease(&as->lock);
		as = (AudioStreamer *)ListNextItem(&as->nd);
	}
}

// FUNCTION: GAMEMD 0x00408270
void AudioStreamerPauseAllStreams(void)
{
#ifdef RA2_MODERN_BUILD
	std::lock_guard stream(streamLock);
#endif
	AudioStreamer * as;

	if (!initialized) {
		return;
	}
	as = (AudioStreamer *)ListFirstItem(&streams);
	while (as) {
		AudioStreamerPause(as);
		as = (AudioStreamer *)ListNextItem(&as->nd);
	}
}

// FUNCTION: GAMEMD 0x004082F0
void AudioStreamerResumeAllStreams(void)
{
#ifdef RA2_MODERN_BUILD
	std::lock_guard stream(streamLock);
#endif
	AudioStreamer * as;

	if (!initialized) {
		return;
	}
	as = (AudioStreamer *)ListFirstItem(&streams);
	while (as) {
		AudioStreamerResume(as);
		as = (AudioStreamer *)ListNextItem(&as->nd);
	}
}

// FUNCTION: GAMEMD 0x00408390
void AudioStreamerFadeOutAllStreams(void)
{
#ifdef RA2_MODERN_BUILD
	std::lock_guard stream(streamLock);
#endif
	AudioStreamer * as;

	if (!initialized) {
		return;
	}
	as = (AudioStreamer *)ListFirstItem(&streams);
	while (as) {
		AudioStreamerFadeOut(as);
		as = (AudioStreamer *)ListNextItem(&as->nd);
	}
}

// FUNCTION: GAMEMD 0x004083D0
void AudioStreamerFadeInAllStreams(void)
{
#ifdef RA2_MODERN_BUILD
	std::lock_guard stream(streamLock);
#endif
	AudioStreamer * as;

	if (!initialized) {
		return;
	}
	as = (AudioStreamer *)ListFirstItem(&streams);
	while (as) {
		AudioStreamerFadeIn(as);
		as = (AudioStreamer *)ListNextItem(&as->nd);
	}
}

// FUNCTION: GAMEMD 0x00408410
int AudioStreamerAllFaded(void)
{
#ifdef RA2_MODERN_BUILD
	std::lock_guard stream(streamLock);
#endif
	AudioStreamer * as;

	if (!initialized) {
		return 1;
	}
	as = (AudioStreamer *)ListFirstItem(&streams);
	while (as) {
		if (AudioStreamerIsFading(as)) {
			return 0;
		}
		as = (AudioStreamer *)ListNextItem(&as->nd);
	}
	return 1;
}
