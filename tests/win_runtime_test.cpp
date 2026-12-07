// SPDX-License-Identifier: MIT
// Copyright 2026 ra2-decomp contributors

#include "always.h"
#include "auddev.h"
#include "audlock.h"
#include "audplay.h"
#include "audtimer.h"
#include "blowfish.h"
#if defined(RA2_MODERN_BUILD) && defined(_WIN64)
#include "abuffer.h"
#include "zbuffer.h"
#include "event.h"
#include "fly.h"
LRESULT CALLBACK Windows_Procedure(HWND, UINT, WPARAM, LPARAM);
#endif
#include "cd.h"
#include "cdfile.h"
#include "gametime.h"
#include "globals.h"
#include "milsectmr.h"
#include "movies.h"
#include "modern_atl/atlcom.h"
#include "mstimer.h"
#include "swizzle.h"
#include "volinfo.h"
#ifdef RA2_MODERN_BUILD
#include "_map.h"
#include "ahandle.h"
#include "audcache.h"
#include "auddsnd.h"
#include "audbag.h"
#include "audevent.h"
#include "audstrm.h"
#include "ccfile.h"
#include "ccini.h"
#include "ccrand.h"
#include "ramfile.h"
#include "theme.h"
#include "voc.h"
#include "vox.h"
#include "vqaplayp.h"
#include "_rect.h"
#include "_rules.h"
#include "classfactory.h"
#include "cstream.h"
#include "house.h"
#include "houstype.h"
#include "isun.h"
#include "layer.h"
#include "rules.h"
#include "saveload.h"
#include "savever.h"
#include "scenario.h"
#include "session.h"
#include "tactical.h"
#include "vein.h"
#include "wstring.h"
#include "widewstring.h"
#include <algorithm>
#include <crtdbg.h>
#include <cwchar>
#include <malloc.h>
#include <memory>
bool Put_All(IStream * stream, int save_net);
extern ListHead Voc_StaticSoundListHead;
AudioEventClass * __fastcall Audio_Event_Type_Find(char const * name);
void AudioServiceAllEvents();
void AudioKillAllEvents();
void AudioEventCloseDown();
extern int AudioEventsCount;
extern ListHead Vox_QueuedInterrupts;
extern ListHead Vox_CriticalSpeechQueue;
extern ListHead Vox_SpeechQueuesByPriority[4];
extern int Vox_NextSpeechId;
extern int Vox_SpeechQueuesInitialized;
extern AudioStreamer * Vox_SpeechStreamer;
extern AudioStreamer * Vox_TauntStreamer;
extern AudioDevice * AudioMainDevice;
extern AudioAttribs AudioMasterData;
namespace Randomizer { extern Random2Class Global; }
void __fastcall Speech_Enqueue(VoxClass * vox, int type, int priority);
char const * Vox_Name(VoxType vox);
void Flush_Speech(void);
void Aux_Stream_Shutdown(void);
void Audio_Close_Device(void);
void AudioLoseFocus(void);
void AudioRegainFocus(void);
void __fastcall AUD_service_attribs(AudioDevice * dev);
int __fastcall audioEventNextSample(AudioChannel * chan);
void __fastcall RA2_BindChannelTestBuffer(AudioChannel * chan, LPDIRECTSOUNDBUFFER dsbuf);
AudioChannel * __fastcall AudioDeviceGetChannelForFormat(AudioDevice * dev, int type, AudioFormat const * preferred);
long __cdecl RA2_VQA_LoadAudioChunk(int kind, VQAHandleP * vqap, unsigned long iffsize);
#endif

#include <atomic>
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

namespace CopyProtection {
bool IsLauncherRunning(void);
bool NotifyLauncher(void);
bool CheckProtectedData(void);
void ShutDown(void);
}

void Audio_Update(void);
bool RA2_Bink_Is_Available(void);
bool RA2_Bink_Probe_Module(char const * dll_name);

namespace {

#define TEST_CHECK(cond, msg)                                                                  \
	do {                                                                                       \
		if (!(cond)) {                                                                         \
			std::fprintf(stderr, "[FAIL] %s (%s:%d)\n", (msg), __FILE__, __LINE__);            \
			return false;                                                                      \
		}                                                                                      \
	} while (0)

bool Test_Blowfish_Builtin(void)
{
	std::printf("[TEST 1] Built-in C++ Blowfish (no COM/blowfish.dll)...\n");

	// Standard Bruce Schneier Blowfish ECB test vectors.
	struct Vector {
		unsigned char Key[32];
		int KeyLen;
		unsigned char Plain[8];
		unsigned char Cipher[8];
	};
	static const Vector vectors[] = {
		{
			{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, 8,
			{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
			{0x4E, 0xF9, 0x97, 0x45, 0x61, 0x98, 0xDD, 0x78}
		},
		{
			{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, 8,
			{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF},
			{0x51, 0x86, 0x6F, 0xD5, 0xB8, 0x5E, 0xCB, 0x8A}
		},
		{
			{0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF}, 8,
			{0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11},
			{0x61, 0xF9, 0xC3, 0x80, 0x22, 0x81, 0xB0, 0x96}
		},
		{
			{'a','b','c','d','e','f','g','h','i','j','k','l','m',
			 'n','o','p','q','r','s','t','u','v','w','x','y','z'}, 26,
			{'B','L','O','W','F','I','S','H'},
			{0x32, 0x4E, 0xD0, 0xFE, 0xF4, 0x13, 0xA2, 0x03}
		},
	};

	BlowfishEngine bf;
	for (size_t i = 0; i < sizeof(vectors) / sizeof(vectors[0]); ++i) {
		bf.Submit_Key(vectors[i].Key, vectors[i].KeyLen);
		unsigned char enc[8] = {};
		unsigned char dec[8] = {};
		TEST_CHECK(bf.Encrypt(vectors[i].Plain, 8, enc) == 8, "Encrypt returned 8");
		TEST_CHECK(std::memcmp(enc, vectors[i].Cipher, 8) == 0, "Blowfish vector ciphertext mismatch");
		TEST_CHECK(bf.Decrypt(enc, 8, dec) == 8, "Decrypt returned 8");
		TEST_CHECK(std::memcmp(dec, vectors[i].Plain, 8) == 0, "Blowfish vector plaintext round-trip mismatch");
	}

	// Test 56-byte max key, multi-block + trailing tail bytes, and in-place operation.
	unsigned char max_key[56];
	for (int i = 0; i < 56; ++i) {
		max_key[i] = static_cast<unsigned char>(i * 7 + 3);
	}
	bf.Submit_Key(max_key, 56);

	unsigned char src[67];
	for (int i = 0; i < 67; ++i) {
		src[i] = static_cast<unsigned char>((i * 13 + 5) & 0xFF);
	}
	unsigned char buf[67];
	std::memcpy(buf, src, sizeof(src));
	TEST_CHECK(bf.Encrypt(buf, sizeof(buf), buf) == static_cast<int>(sizeof(buf)), "In-place encrypt failed");
	TEST_CHECK(std::memcmp(buf, src, 64) != 0, "Encrypted blocks unexpectedly equal plaintext");
	TEST_CHECK(std::memcmp(buf + 64, src + 64, 3) == 0, "Trailing partial block altered");
	TEST_CHECK(bf.Decrypt(buf, sizeof(buf), buf) == static_cast<int>(sizeof(buf)), "In-place decrypt failed");
	TEST_CHECK(std::memcmp(buf, src, sizeof(src)) == 0, "Multi-block round-trip mismatch");

	// Test NULL output pointer (in-place mode).
	TEST_CHECK(bf.Encrypt(buf, 16, NULL) == 16, "NULL-dst in-place encrypt failed");
	TEST_CHECK(std::memcmp(buf, src, 16) != 0, "NULL-dst encrypt did not transform data");
	TEST_CHECK(bf.Decrypt(buf, 16, NULL) == 16, "NULL-dst in-place decrypt failed");
	TEST_CHECK(std::memcmp(buf, src, 16) == 0, "NULL-dst decrypt round-trip mismatch");

	// Unkeyed passthrough and null/zero guards.
	bf.Submit_Key(NULL, 0);
	unsigned char pass[16] = {};
	TEST_CHECK(bf.Encrypt(src, 16, pass) == 16, "Unkeyed encrypt failed");
	TEST_CHECK(std::memcmp(pass, src, 16) == 0, "Unkeyed encrypt modified payload");
	TEST_CHECK(bf.Encrypt(NULL, 16, pass) == 0, "Null encrypt guard failed");
	TEST_CHECK(bf.Decrypt(NULL, 16, pass) == 0, "Null decrypt guard failed");
	TEST_CHECK(bf.Encrypt(src, 0, pass) == 0, "Zero-length encrypt guard failed");

	std::printf("  PASS\n");
	return true;
}

bool Test_AudLock_And_Channel_Safety(void)
{
	std::printf("[TEST 2] Atomic audlock.h stress & channel list safety...\n");
	TEST_CHECK(sizeof(Lock) == 4, "Lock ABI size must remain 4 bytes");

	Lock shared_lock;
	LockInit(&shared_lock);
	TEST_CHECK(NotLocked(&shared_lock), "Fresh lock must be NotLocked");
	TEST_CHECK(!Locked(&shared_lock), "Fresh lock must not be Locked");
	TEST_CHECK(LockAcquire(&shared_lock) == 0, "First LockAcquire must match post-increment return (0)");
	TEST_CHECK(LockAcquire(&shared_lock) == 1, "Second LockAcquire must match post-increment return (1)");
	LockRelease(&shared_lock);
	LockRelease(&shared_lock);
	TEST_CHECK(NotLocked(&shared_lock), "Lock must return to NotLocked after paired releases");

	const int kThreads = 4;
	const int kIters = 50000;
	std::atomic<bool> start_flag{false};
	std::vector<std::thread> workers;
	workers.reserve(kThreads);
	for (int t = 0; t < kThreads; ++t) {
		workers.emplace_back([&]() {
			while (!start_flag.load(std::memory_order_acquire)) {
			}
			for (int i = 0; i < kIters; ++i) {
				LockAcquire(&shared_lock);
				LockRelease(&shared_lock);
			}
		});
	}
	start_flag.store(true, std::memory_order_release);
	for (auto & th : workers) {
		th.join();
	}
	TEST_CHECK(NotLocked(&shared_lock) && shared_lock.count == 0, "Paired atomic acquire/release lost updates");

	// Stress underflow clamping under contention so count never turns negative.
	std::atomic<bool> saw_negative{false};
	start_flag.store(false, std::memory_order_relaxed);
	workers.clear();
	for (int t = 0; t < kThreads; ++t) {
		workers.emplace_back([&, t]() {
			while (!start_flag.load(std::memory_order_acquire)) {
			}
			for (int i = 0; i < 20000; ++i) {
				if ((i + t) & 1) {
					LockAcquire(&shared_lock);
				} else {
					LockRelease(&shared_lock);
				}
				if (shared_lock.count < 0) {
					saw_negative.store(true, std::memory_order_relaxed);
				}
			}
		});
	}
	start_flag.store(true, std::memory_order_release);
	for (auto & th : workers) {
		th.join();
	}
	TEST_CHECK(!saw_negative.load(std::memory_order_relaxed), "Lock count became negative under contention");
	while (Locked(&shared_lock)) {
		LockRelease(&shared_lock);
	}
	TEST_CHECK(NotLocked(&shared_lock), "Lock failed to drain to zero");

	// Verify audioAddChannel + idempotent audioRemoveChannel acquire driver lock in order.
	static int drv_lock_depth = 0;
	static int drv_lock_calls = 0;
	static int drv_unlock_calls = 0;
	static int drv_order_bad = 0;
	static AudioDevice * locked_dev = NULL;
	drv_lock_depth = 0;
	drv_lock_calls = 0;
	drv_unlock_calls = 0;
	drv_order_bad = 0;

	AudioChannelDriver mock_drv = {};
	mock_drv.lock = [](AudioChannel *) {
		if (locked_dev && Locked(&locked_dev->channelAccess)) {
			drv_order_bad = 1;
		}
		++drv_lock_depth;
		++drv_lock_calls;
#ifdef RA2_MODERN_BUILD
		return 0;
#endif
	};
	mock_drv.unlock = [](AudioChannel *) {
		if (locked_dev && Locked(&locked_dev->channelAccess)) {
			drv_order_bad = 1;
		}
		--drv_lock_depth;
		++drv_unlock_calls;
#ifdef RA2_MODERN_BUILD
		return 0;
#endif
	};

	AudioDevice dev;
	std::memset(&dev, 0, sizeof(dev));
	ListInit(&dev.channelList);
	LockInit(&dev.channelAccess);
	dev.driver = &mock_drv;
	locked_dev = &dev;

	AudioChannel ch1, ch2;
	std::memset(&ch1, 0, sizeof(ch1));
	std::memset(&ch2, 0, sizeof(ch2));
	ListNodeInit(&ch1.nd);
	ListNodeInit(&ch2.nd);

	audioAddChannel(&dev, &ch1);
	audioAddChannel(&dev, &ch2);
	TEST_CHECK(dev.channels == 2 && NotLocked(&dev.channelAccess), "Channel add count/lock mismatch");
	TEST_CHECK(drv_lock_depth == 0 && drv_lock_calls == 2 && drv_unlock_calls == 2 && !drv_order_bad,
		"audioAddChannel driver lock ordering mismatch");

	audioRemoveChannel(&ch1);
	TEST_CHECK(dev.channels == 1 && ch1.Device == NULL && NotLocked(&dev.channelAccess), "Channel remove mismatch");
	audioRemoveChannel(&ch1);
	TEST_CHECK(dev.channels == 1, "Idempotent second audioRemoveChannel decremented count");
	audioRemoveChannel(&ch2);
	TEST_CHECK(dev.channels == 0 && NotLocked(&dev.channelAccess), "Final channel count must be 0");
	TEST_CHECK(drv_lock_depth == 0 && drv_lock_calls == 4 && drv_unlock_calls == 4 && !drv_order_bad,
		"audioRemoveChannel driver lock ordering mismatch");
	locked_dev = NULL;

#ifdef RA2_MODERN_BUILD
	dev.driver = AudioSystemDSD->driver;
	dev.DefaultFormat.Rate = 22050;
	AudioChannel * channel = audioChannelCreate(&dev);
	TEST_CHECK(channel && channel->drvData && channel->current_format.Rate == dev.DefaultFormat.Rate &&
		channel->frameTime && channel->bufferTime == channel->frameTime * 4,
		"DirectSound channel ownership, format and streamer timing");
	audioChannelDestroy(channel);
	AudioSetUp();
	if (AudioSystem *system = AudioLoadSystem(AudioSystemDSD)) {
		TEST_CHECK(system->master == AudioSystemDSD && system->numUnits == 1 && AudioNumberOfDevices() == 1,
			"DirectSound enumeration must preserve the system's driver pointer");
	}
	AudioCloseDown();
#endif

	std::printf("  PASS\n");
	return true;
}

bool Test_Timers_Monotonic_And_No_Tick0_Wrap(void)
{
	std::printf("[TEST 3] Monotonic timers & GameTime tick-0/64-bit safety...\n");

	GameTimeClass gt;
	unsigned int t0 = gt.Get_Time();
	TEST_CHECK(t0 < 1000U, "GameTimeClass tick-0 wrapped to MAX_ULONG");
	Sleep(20);
	unsigned int t1 = gt.Get_Time();
	TEST_CHECK(t1 >= t0 && (t1 - t0) >= 5U && (t1 - t0) < 5000U, "GameTimeClass did not advance monotonically");

	unsigned int gt50_a = Get_Game_Time_50();
	Sleep(20);
	unsigned int gt50_b = Get_Game_Time_50();
	TEST_CHECK(gt50_b >= gt50_a, "Get_Game_Time_50 was not monotonic");

	{
		MillisecondTimerClass mt;
		double prev = static_cast<double>(mt);
		double first = prev;
		for (int i = 0; i < 500; ++i) {
			double cur = static_cast<double>(mt);
			TEST_CHECK(cur >= prev, "MillisecondTimerClass went backwards");
			prev = cur;
		}
		Sleep(20);
		double after = static_cast<double>(mt);
		TEST_CHECK(after >= prev && (after - first) >= 5.0 && (after - first) < 5000.0,
			"MillisecondTimerClass failed to advance cleanly");
	}

	{
		MillisecondSystemTimerClass mst;
		int m0 = mst();
		Sleep(20);
		int m1 = static_cast<int>(mst);
		int delta = m1 - m0;
		TEST_CHECK(delta >= 5 && delta < 5000, "MillisecondSystemTimerClass failed to advance");
	}

	InitAudioTimer();
	TimeStamp a0 = AudioGetTime();
	Sleep(20);
	TimeStamp a1 = AudioGetTime();
	TEST_CHECK(a1 >= a0 && (a1 - a0) >= 5 && (a1 - a0) < 5000, "AudioGetTime failed to advance monotonically");

	std::printf("  PASS\n");
	return true;
}

bool Test_Bink_Missing_Graceful_Skip(void)
{
	std::printf("[TEST 4] Dynamic Bink missing-DLL & partial-export probe...\n");

	TEST_CHECK(RA2_Bink_Probe_Module("nonexistent_bink_probe_999.dll") == false,
		"Missing DLL probe must return false");
	TEST_CHECK(RA2_Bink_Probe_Module("kernel32.dll") == false,
		"Partial/non-Bink DLL probe must return false and unload cleanly");

	BinkHandle bink("definitely_missing_test_movie.bik");
	TEST_CHECK(bink.Bink == NULL, "Missing movie/DLL must leave Bink NULL");
	TEST_CHECK(bink.Is_Complete() == true, "Missing Bink must report complete");
	TEST_CHECK(bink.Render_Frame() == false, "Missing Bink Render_Frame must return false");
	TEST_CHECK(bink.Frame_Time() == 0, "Missing Bink Frame_Time must return 0");
	TEST_CHECK(bink.Current_Time() == 0, "Missing Bink Current_Time must return 0");
	bink.Set_Position(10, 20);
	bink.Seek_To_Frame(0);
	bink.Pause(true);
	bink.Check_Frame_Ready();
	bink.Redraw();
	bink.Update_Focus();
	bink.Play();
	bink.Close();

	BinkMovieHandle mh(new BinkHandle("definitely_missing_test_movie.bik"));
	TEST_CHECK(mh.Width == 0 && mh.Height == 0, "BinkMovieHandle width/height must be 0 when unopened");
	TEST_CHECK(mh.FramesLeft() == true, "BinkMovieHandle must report complete when unopened");
	TEST_CHECK(mh.AdvanceFrame() == false, "BinkMovieHandle AdvanceFrame must return false");
	TEST_CHECK(mh.Timing() == 0, "BinkMovieHandle Timing must return 0");
	mh.Pause(true);
	mh.Waiting();
	mh.SetPosition(0, 0);
	mh.SeekToFrame(0);
	mh.Blit();
	mh.Stop();

	std::printf("  PASS\n");
	return true;
}

bool Test_CopyProtection_And_FPU(void)
{
	std::printf("[TEST 5] CopyProtection non-destruct & _control87 FPU chop parity...\n");

	TEST_CHECK(CopyProtection::IsLauncherRunning() == true, "IsLauncherRunning must pass in modern build");
	TEST_CHECK(CopyProtection::NotifyLauncher() == true, "NotifyLauncher must pass in modern build");
	TEST_CHECK(CopyProtection::CheckProtectedData() == true, "CheckProtectedData must pass in modern build");
	CopyProtection::ShutDown();

	// Verify local CD-ROM fallback succeeds without an optical drive.
	int prev_drive = CDFileClass::Get_CD_Drive();
	CDFileClass::Set_CD_Drive(-1);
	CD::Set_Required_Disk(DISK_ANY);
	TEST_CHECK(CD::Get_Required_Disk() == DISK_LOCAL, "No-optical-drive fallback must select DISK_LOCAL");
	TEST_CHECK(CD().Force_Available(DISK_ANY) == true, "CD::Force_Available must succeed without optical drive");
	TEST_CHECK(VolumeCheck() == true, "VolumeCheck must succeed in DISK_LOCAL mode");
	CDFileClass::Set_CD_Drive(prev_drive);

	// Verify 64-bit GlobalMemoryStatusEx reporting avoids 4 GB wrap to 0 MB.
	MEMORYSTATUSEX mem_ex = {};
	mem_ex.dwLength = sizeof(mem_ex);
	TEST_CHECK(GlobalMemoryStatusEx(&mem_ex) != FALSE, "GlobalMemoryStatusEx failed");
	unsigned __int64 ram_mb = (mem_ex.ullTotalPhys + 0xA0000ULL) >> 20;
	TEST_CHECK(ram_mb >= 256ULL, "GlobalMemoryStatusEx reported implausibly small RAM");

	// Verify _control87(_RC_CHOP, _MCW_RC) matches startup FPU rounding setup.
	unsigned int prev_cw = _control87(0, 0);
	_control87(_RC_CHOP, _MCW_RC);
	unsigned int cur_cw = _control87(0, 0);
	TEST_CHECK((cur_cw & _MCW_RC) == _RC_CHOP, "_control87 did not select _RC_CHOP");
	TEST_CHECK(FPU_FLAG == 0x0E7F, "Default FPU_FLAG x87 chop word changed unexpectedly");
	_control87(prev_cw, _MCW_RC);

	std::printf("  PASS\n");
	return true;
}

bool Test_LAA_HighBit_Pointer_Safety(void)
{
	std::printf("[TEST 6] /LARGEADDRESSAWARE >2 GB pointer/swizzle safety...\n");

	// Verify SwizzleManagerClass resolves mixed <2GB and >=2GB IDs cleanly.
	SwizzleManagerClass swizzler;
	int targets[6] = {10, 20, 30, 40, 50, 60};
	const uintptr_t old_ids[6] = {
		0xFFFFF000U,
		0x00100010U,
		0x80000000U,
		0x7FFFFFF8U,
		0xC0DE1234U,
		0x80000004U,
	};
	void * ptrs[7];
	for (int i = 0; i < 6; ++i) {
		ptrs[i] = reinterpret_cast<void *>(old_ids[i]);
		TEST_CHECK(swizzler.Swizzle(&ptrs[i]) == S_OK, "Swizzle() failed");
		TEST_CHECK(ptrs[i] == NULL, "Swizzle() must zero pointer slot");
	}
	// Add a duplicate request for a high-bit ID to verify multi-reference fixup.
	ptrs[6] = reinterpret_cast<void *>(old_ids[0]);
	TEST_CHECK(swizzler.Swizzle(&ptrs[6]) == S_OK, "Duplicate Swizzle() failed");
	// Announce in reverse order to force qsort across signed/unsigned boundary.
	for (int i = 5; i >= 0; --i) {
		TEST_CHECK(swizzler.Here_I_Am(static_cast<LONG>(old_ids[i]), &targets[i]) == S_OK, "Here_I_Am() failed");
	}
	TEST_CHECK(swizzler.Reset() == S_OK, "Swizzle Reset() failed");
	for (int i = 0; i < 6; ++i) {
		TEST_CHECK(ptrs[i] == &targets[i], "High-bit swizzle ID resolved to wrong target");
	}
	TEST_CHECK(ptrs[6] == &targets[0], "Duplicate high-bit swizzle ID resolved to wrong target");

	LONG fetched_id = 0;
	void * high_ptr = reinterpret_cast<void *>(static_cast<uintptr_t>(0x9ABCDEF0U));
	TEST_CHECK(swizzler.Fetch_Swizzle_ID(high_ptr, &fetched_id) == S_OK, "Fetch_Swizzle_ID failed");
#ifdef _WIN64
	TEST_CHECK(fetched_id != 0, "Fetch_Swizzle_ID returned the null ID");
#else
	TEST_CHECK(static_cast<DWORD>(fetched_id) == 0x9ABCDEF0U, "Fetch_Swizzle_ID mangled high-bit address");
#endif

	// Verify unsigned HWND > 1 check passes for high-bit handles.
	HWND high_hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x80012340U));
	TEST_CHECK(reinterpret_cast<uintptr_t>(high_hwnd) > 1U, "High-bit HWND check failed");

	std::printf("  PASS\n");
	return true;
}

#if defined(RA2_MODERN_BUILD) && defined(_WIN64)
struct ReleasePage {
	void operator()(void *page) const { VirtualFree(page, 0, MEM_RELEASE); }
};

template<class Ring>
bool Check_High_Ring()
{
	Ring ring(Rect(0, 0, 8, 4));
	uintptr_t start = ring.Get_Buffer_Offset(Point2D(0, 0));
	uintptr_t end = ring.Get_Buffer_End();
	TEST_CHECK(start > 0x100000000ULL && end - start == 64, "Ring allocation must be above 4 GiB");
	TEST_CHECK(ring.Wrap_Overflow(end + 2) == start + 2 && ring.Wrap_Underflow(start - 2) == end - 2,
		"Ring address wrap lost high bits");
	ring.Set(end - 4, 2, 0x35da);
	TEST_CHECK(*reinterpret_cast<unsigned short *>(end - 4) == 0x35da &&
		*reinterpret_cast<unsigned short *>(end - 2) == 0x35da, "Ring write lost address or width");
	ring.Pan(0, -1, 0x4617);
	TEST_CHECK(ring.Get_Buffer_Offset(Point2D(0, 0)) == end - 16 &&
		*reinterpret_cast<unsigned short *>(end - 2) == 0x4617, "Ring negative pan failed");
	return true;
}

bool Test_Native64_Pointers()
{
	std::printf("[TEST 10] Native x64 >4 GiB swizzle, ring buffers, WNDPROC and wire layout...\n");

	using Page = std::unique_ptr<void, ReleasePage>;
	Page first(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT | MEM_TOP_DOWN, PAGE_READWRITE));
	uintptr_t high = reinterpret_cast<uintptr_t>(first.get());
	constexpr uintptr_t step = 0x100000000ULL;
	TEST_CHECK(high > step, "Allocate a real page above 4 GiB");
	Page second;
	for (uintptr_t i = 1; i <= 64 && high > (i + 1) * step && !second; ++i) {
		second.reset(VirtualAlloc(reinterpret_cast<void *>(high - i * step), 4096,
			MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
	}
	TEST_CHECK(second && static_cast<DWORD>(high) == static_cast<DWORD>(reinterpret_cast<uintptr_t>(second.get())),
		"Allocate two pages above 4 GiB with identical low 32 bits");

	SwizzleManagerClass writer;
	LONG first_id, second_id, repeated;
	TEST_CHECK(writer.Fetch_Swizzle_ID(first.get(), &first_id) == S_OK &&
		writer.Fetch_Swizzle_ID(second.get(), &second_id) == S_OK &&
		writer.Fetch_Swizzle_ID(first.get(), &repeated) == S_OK &&
		first_id && second_id && first_id != second_id && repeated == first_id, "Stable distinct COM save IDs");
	SwizzleManagerClass reader;
	void *slots[] = { first.get(), second.get(), first.get(),
		reinterpret_cast<void *>(static_cast<uintptr_t>(first_id)),
		reinterpret_cast<void *>(static_cast<uintptr_t>(second_id)) };
	for (void *&slot : slots) {
		TEST_CHECK(reader.Swizzle(&slot) == S_OK && slot == nullptr, "Queue a native or compact fixup");
	}
	TEST_CHECK(reader.Announce_Native(reinterpret_cast<uintptr_t>(second.get()), first.get()) == S_OK &&
		reader.Announce_Native(high, second.get()) == S_OK &&
		reader.Here_I_Am(second_id, first.get()) == S_OK && reader.Here_I_Am(first_id, second.get()) == S_OK,
		"Announce native and compact IDs in reverse order");
	TEST_CHECK(reader.Reset() == S_OK && slots[0] == second.get() && slots[1] == first.get() &&
		slots[2] == second.get() && slots[3] == second.get() && slots[4] == first.get(), "Full-width fixups");

	Page low;
	for (uintptr_t address = 0x10000000; address < 0x11000000 && !low; address += 0x10000) {
		low.reset(VirtualAlloc(reinterpret_cast<void *>(address), 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
	}
	TEST_CHECK(low, "Allocate a low-VA native page in the COM ID range");
	uintptr_t low_address = reinterpret_cast<uintptr_t>(low.get());
	void *native = low.get();
	void *compact = low.get();
	void *ini = first.get();
	char hex_id[17];
	std::snprintf(hex_id, sizeof(hex_id), "%p", first.get());
	TEST_CHECK(reader.Swizzle_Native(&native) == S_OK && reader.Swizzle(&compact) == S_OK &&
		reader.Swizzle_Native(&ini) == S_OK && reader.Announce_INI(hex_id, low.get()) == S_OK &&
		reader.Here_I_Am(static_cast<LONG>(low_address), second.get()) == S_OK &&
		reader.Announce_Native(low_address, first.get()) == S_OK && reader.Reset() == S_OK &&
		native == first.get() && compact == second.get() && ini == low.get(),
		"Overlapping compact and native IDs and full-width INI keys stay independent");
	void *missing = second.get();
	TEST_CHECK(reader.Swizzle_Native(&missing) == S_OK && FAILED(reader.Reset()) && missing == nullptr,
		"Missing native IDs fail without applying stale fixups");
	void *discarded = first.get();
	TEST_CHECK(reader.Swizzle_Native(&discarded) == S_OK, "Queue a fixup for an abandoned load");
	reader.Discard();
	TEST_CHECK(reader.Announce_Native(high, second.get()) == S_OK && reader.Reset() == S_OK && discarded == nullptr,
		"Abandoned loads discard all pending references");

	TEST_CHECK(Check_High_Ring<ABuffer>() && Check_High_Ring<ZBuffer>(), "Both high-address pixel rings");
	HWND window = CreateWindowExA(0, "STATIC", "native64", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
	TEST_CHECK(window, "Create message-only callback test window");
	LONG_PTR previous = SetWindowLongPtrA(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Windows_Procedure));
	LRESULT copied = previous ? SendMessageA(window, WM_GETTEXT, 32, reinterpret_cast<LPARAM>(first.get())) : 0;
	if (previous) SetWindowLongPtrA(window, GWLP_WNDPROC, previous);
	DestroyWindow(window);
	TEST_CHECK(copied == 8 && std::strcmp(static_cast<char *>(first.get()), "native64") == 0,
		"Game WNDPROC forwarded the full LPARAM buffer to DefWindowProc");

	EventClass event;
	event.Type = EventClass::ADDPLAYER;
	event.Data.Variable.Size = 0x01020304;
	event.Data.Variable.Pointer = first.get();
	EventClass wire = event.Wire_Image();
	const unsigned char expected[] = {0, 0, 0, 0, 4, 3, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0};
	TEST_CHECK(std::memcmp(wire.Data.DataBuffer, expected, sizeof(expected)) == 0 &&
		event.Data.Variable.Pointer == first.get(), "ADDPLAYER keeps the x86 wire size field and omits native addresses");

	std::printf("  PASS (pages %p and %p)\n", first.get(), second.get());
	return true;
}

bool Test_Native64_Object_Stream()
{
	std::printf("[TEST 11] Native x64 object stream and reference fixup...\n");
	auto source = std::make_unique<FlyLocomotionClass>();
	auto loaded = std::make_unique<FlyLocomotionClass>();
	IStreamPtr stream;
	TEST_CHECK(CreateStreamOnHGlobal(nullptr, TRUE, &stream) == S_OK, "Create object stream");
	TEST_CHECK(source->Save(stream, TRUE) == S_OK && source->IsDirty() == S_FALSE, "Save native object");
	ULARGE_INTEGER size;
	STATSTG stat = {};
	TEST_CHECK(source->GetSizeMax(&size) == S_OK && stream->Stat(&stat, STATFLAG_NONAME) == S_OK &&
		size.QuadPart == stat.cbSize.QuadPart && size.QuadPart == sizeof(uintptr_t) + sizeof(*source),
		"Object size includes its full-width key");
	LARGE_INTEGER start = {};
	uintptr_t key = 0;
	TEST_CHECK(stream->Seek(start, STREAM_SEEK_SET, nullptr) == S_OK &&
		stream->Read(&key, sizeof(key), nullptr) == S_OK && key == reinterpret_cast<uintptr_t>(source.get()) &&
		key > 0x100000000ULL, "Read high-address object key");
	void *vptrs[2] = {};
	TEST_CHECK(stream->Write(vptrs, sizeof(vptrs), nullptr) == S_OK, "Simulate unusable saved vptrs");
	void *reference = source.get();
	TEST_CHECK(Swizzler.Swizzle(&reference) == S_OK && stream->Seek(start, STREAM_SEEK_SET, nullptr) == S_OK &&
		loaded->Load(stream) == S_OK && Swizzler.Reset() == S_OK && reference == loaded.get(),
		"Load and resolve to a new real object");
	IPersistStream *persist = loaded.get();
	ILocomotion *locomotion = loaded.get();
	TEST_CHECK(persist->IsDirty() == S_OK && locomotion->Is_Powered(), "Both live interface vptrs survived load");
	--size.QuadPart;
	TEST_CHECK(stream->SetSize(size) == S_OK && stream->Seek(start, STREAM_SEEK_SET, nullptr) == S_OK &&
		FAILED(loaded->Load(stream)) && persist->IsDirty() == S_OK, "Reject short native image before mutating object");
	std::printf("  PASS\n");
	return true;
}
#endif

#ifdef RA2_MODERN_BUILD
bool Test_Speech_Queue_Allocation()
{
	VoxClass voice("RuntimeTestSpeechQueue");
	int const voiceIndex = Vox_From_Name(voice.Name);
	TEST_CHECK(voiceIndex >= 0, "Register speech queue fixture");

	ListHead savedQueue = Vox_CriticalSpeechQueue;
	int const savedId = Vox_NextSpeechId;
	ListInit(&Vox_CriticalSpeechQueue);
	Speech_Enqueue(&voice, 0, 3);
	ListNode * node = ListFirstItem(&Vox_CriticalSpeechQueue);
	// The queued record contains its list links, voice pointer and four integer fields.
	size_t const recordBytes = sizeof(ListNode) + sizeof(VoxClass *) + 4 * sizeof(int);
	bool const queued = voice.State == 1 && node && _msize(node) >= recordBytes;
	bool const heapValid = _CrtCheckMemory() != 0;
	VoxClass::SilenceIndex(voiceIndex);
	bool const released = !ListFirstItem(&Vox_CriticalSpeechQueue) && voice.State == 2;
	Vox_CriticalSpeechQueue = savedQueue;
	Vox_NextSpeechId = savedId;

	TEST_CHECK(queued, "Speech allocation fits the native queue record");
	TEST_CHECK(heapValid && released && _CrtCheckMemory(), "Speech enqueue and cancellation preserve the CRT heap");
	std::puts("  PASS speech queue allocation and cancellation");
	return true;
}

bool Test_Combat_Audio()
{
	std::atomic<bool> passed{true};
	std::vector<std::thread> decoders;
	for (int worker = 0; worker < 8; ++worker) {
		decoders.emplace_back([&, worker] {
			unsigned char mono[] = {0, 0, 0, 0, 0x91, 0xa2, 0xb3};
			unsigned char stereo[] = {0, 0, 0, 0, 0, 0, 0, 0, 0x11, 0x11, 0x11, 0x11, 0xaa, 0xaa, 0xaa, 0xaa};
			short pcm[20];
			for (int i = 0; i < 1000; ++i) {
				short first = static_cast<short>(worker * 1000 + i);
				short second = -first;
				std::memcpy(mono, &first, 2);
				std::memcpy(stereo, &first, 2);
				std::memcpy(stereo + 4, &second, 2);
				std::fill_n(pcm, 20, short(0x5555));
				if (AudioDecodeIMABlock(mono, sizeof(mono), 1, pcm + 1, 7) != 7) passed = false;
				int deltas[] = {0, 1, 0, 3, 0, 4, 0};
				for (int j = 0; j < 7; ++j) if (pcm[1 + j] != first + deltas[j]) passed = false;
				if (pcm[0] != 0x5555 || pcm[8] != 0x5555) passed = false;
				if (AudioDecodeIMABlock(stereo, sizeof(stereo), 2, pcm + 1, 18) != 18) passed = false;
				for (int j = 0; j < 9; ++j) {
					if (pcm[1 + j * 2] != first + j || pcm[2 + j * 2] != second - 3 * j) passed = false;
				}
				if (pcm[0] != 0x5555 || pcm[19] != 0x5555) passed = false;
			}
		});
	}
	for (auto & thread : decoders) thread.join();
	TEST_CHECK(passed && _CrtCheckMemory(), "Concurrent short mono/stereo IMA blocks match PCM and retain buffer guards");
	std::puts("  PASS 16000 IMA blocks on 8 decoding threads, exact PCM and guard samples");
	return true;
}

bool Test_Wave_Formats()
{
	struct {
		char riff[4];
		uint32_t riffSize;
		char wave[4], fmt[4];
		uint32_t fmtSize;
		uint16_t tag, channels;
		uint32_t rate, bytesPerSecond;
		uint16_t blockAlign, bits;
		char data[4];
		uint32_t dataSize;
		char pcm[6];
	} wav = {{'R','I','F','F'}, 42, {'W','A','V','E'}, {'f','m','t',' '}, 16,
		1, 2, 200000, 1200000, 6, 24, {'d','a','t','a'}, 6, {}};
	static_assert(offsetof(decltype(wav), pcm) == 44);
	RAMFileClass file(&wav, 44 + sizeof(wav.pcm));
	TEST_CHECK(file.Open(FileClass::READ), "Open in-memory WAV");
	AudioFormat format{};
	int bytes = -1;
	auto read = [&] { return AudioFormatReadWaveFile(&file, &format, &bytes); };
	TEST_CHECK(read() && bytes == 6 && format.Compression == AUDIO_COMPRESS_NONE && format.Rate == 200000 &&
		format.SampleWidth == 3 && format.Channels == 2 && format.BytesPerSecond == 1200000,
		"Read aligned stereo 24-bit PCM at the DirectSound rate limit");
	wav.blockAlign = 3;
	TEST_CHECK(!read() && !bytes, "Reject a stereo 24-bit WAV with mono block alignment");
	wav.channels = 1;
	wav.bytesPerSecond = wav.rate * wav.blockAlign;
	TEST_CHECK(read() && format.Channels == 1 && format.BytesPerSecond == 600000, "Read aligned mono 24-bit PCM");
	for (uint32_t rate : {0u, 200001u, 100000000u}) {
		wav.rate = rate;
		wav.bytesPerSecond = rate * wav.blockAlign;
		TEST_CHECK(!read() && !bytes, "Reject out-of-range WAV rates before sizing the music ring");
	}
	std::puts("  PASS WAV rate boundaries and 24-bit PCM block alignment");
	return true;
}

bool Test_Event_Channel_Reuse(AudioDevice * device)
{
	struct TempBag {
		char name[MAX_PATH]{};
		~TempBag() { if (*name) DeleteFileA(name); }
	} file;
	TEST_CHECK(GetTempFileNameA(".", "aud", 0, file.name), "Reserve combat sample fixture");
	CCFileClass samples(file.name);
	std::vector<unsigned char> blocks(32768, 0);
	TEST_CHECK(samples.Open(FileClass::WRITE) && samples.Write(blocks.data(), blocks.size()) == blocks.size(), "Write IMA audio frames");
	samples.Close();
	TEST_CHECK(samples.Open(FileClass::READ), "Open combat sample fixture");
	AudioIDXEntry entry{"effect", 0, static_cast<int>(blocks.size()), 22050, 8, 256};
	AudioIDXData index{};
	index.SampleCount = 1;
	index.Samples = &entry;
	index.BagFile = &samples;
	TEST_CHECK(AudioEventSetUp(device, &index), "Create audio event/cache pools");
	struct EventScope { ~EventScope() { AudioEventCloseDown(); } } scope;
	auto * effect = Audio_Event_Type_Find("Combat");
	TEST_CHECK(effect && effect->Audio_Event_Type_Add_Sample("effect"), "Register cached combat effect");
	effect->Audio_Event_Type_Set_Limit(4);
	std::atomic<bool> done{false};
	std::thread service([&] {
		while (!done.load()) {
			AudioServiceAllEvents();
			Sleep(1);
		}
	});
	int created = 0;
	for (int burst = 0; burst < 64; ++burst) {
		for (int i = 0; i < 64; ++i) if (AudioEventCreate(effect)) ++created;
		AudioServiceAllEvents();
		if (burst % 4 == 0) AudioKillAllEvents();
	}
	done = true;
	service.join();
	AudioKillAllEvents();
	TEST_CHECK(created == 4096 && !AudioEventsCount && _CrtCheckMemory(), "Recycle 4096 events while callbacks and service run");
	auto * last = AudioEventCreate(effect);
	AudioServiceAllEvents();
	TEST_CHECK(last && last->channel && last->numItems == 1 && last->state == AUDIO_EVENT_PLAYING, "Cached multi-frame sample starts after pool reuse");
	std::puts("  PASS 4096 cached combat events with concurrent service, channel reuse and kill-all");
	AudioKillAllEvents();
	effect->Audio_Event_Type_Set_Delay(100, 100);
	for (int phase : {AUDIO_EVENT_CTRL_ATTACK, AUDIO_EVENT_CTRL_DECAY}) {
		effect->Audio_Event_Type_Set_Flags(AUDIO_EVENT_CTRL_ALL | phase);
		AudioServiceGuard guard;
		AudioEvent * event = AudioEventCreate(effect);
		AudioServiceAllEvents();
		TEST_CHECK(AudioEventsCount == 1 && event && event->numItems == 1 && event->state == AUDIO_EVENT_PLAYING,
			"Play a delayed ALL event whose sole sample is its attack or decay");
		AudioKillAllEvents();
	}
	effect->Audio_Event_Type_Set_Flags(AUDIO_EVENT_CTRL_ALL | AUDIO_EVENT_CTRL_ATTACK | AUDIO_EVENT_CTRL_DECAY);
	TEST_CHECK(AudioEventCreate(effect), "Queue overlapping attack and decay counts");
	AudioServiceAllEvents();
	TEST_CHECK(AudioEventsCount == 0, "Reject attack and decay counts exceeding the sample list");
	std::puts("  PASS delayed single-sample ALL ATTACK and ALL DECAY");
	return true;
}

bool Test_DirectSound_Channels()
{
	LPDIRECTSOUND endpoint = nullptr;
	HRESULT probe = DirectSoundCreate(nullptr, &endpoint, nullptr);
	if (probe == DSERR_NODRIVER) {
		std::puts("  SKIP DirectSound channel playback: no audio endpoint");
		AudioChannelDriver driver{};
		driver.start = driver.lock = driver.unlock = [](AudioChannel *) { return vNO_ERROR; };
		driver.stop = [](AudioChannel * ch) { ch->Control.Status &= ~mAUDIO_CTRL_PLAYING; return vNO_ERROR; };
		AudioDevice device{};
		device.driver = &driver;
		ListInit(&device.channelList);
		AudioAttribsInit(&device.Attribs);
		AudioChannel channel{};
		channel.driver = &driver;
		audioChannelMakeStandard(&channel);
		audioAddChannel(&device, &channel);
		return Test_Event_Channel_Reuse(&device);
	}
	TEST_CHECK(SUCCEEDED(probe) && endpoint, "Probe DirectSound playback endpoint");
	endpoint->Release();
	InitAudioTimer();
	TEST_CHECK(AudioSetUp() == vNO_ERROR, "Initialize audio system");
	struct AudioScope {
		AudioAttribs ** groups[8] = {&Audio_Global_Levels, &AudioSoundAttribs, &AudioScoreAttribs, &AudioVoiceAttribs,
			&AudioFadeAttribs, &AudioGroupAttribs1, &AudioGroupAttribs2, &Audio_CompressionAttribs};
		AudioAttribs attributes[8]{};
		AudioAttribs * saved[8]{};
		AudioScope() {
			for (int i = 0; i < 8; ++i) {
				saved[i] = *groups[i];
				AudioAttribsInit(&attributes[i]);
				*groups[i] = &attributes[i];
			}
		}
		~AudioScope() {
			AudioCloseDown();
			for (int i = 0; i < 8; ++i) *groups[i] = saved[i];
		}
	} scope;
	TEST_CHECK(AudioLoadSystem(AudioSystemDSD), "Load DirectSound driver");
	AudioFormat format{};
	format.Flags = mAUDIO_FORMAT_PCM;
	format.Channels = format.SampleWidth = 2;
	format.Rate = 22050;
	AudioFormatUpdate(&format);
	auto * device = AudioOpenDevice(AUDIO_DEVICE_DEFAULT, &format);
	TEST_CHECK(device, "Open default DirectSound device");
	AudioChannel * channels[4];
	for (auto & channel : channels) {
		channel = AudioDeviceCreateChannel(device);
		TEST_CHECK(channel, "Create independent DirectSound effect channel");
	}
	std::vector<std::thread> players;
	std::atomic<bool> passed{true};
	for (auto channel : channels) {
		players.emplace_back([&, channel] {
			AudioFormat sound = format;
			sound.Compression = AUDIO_COMPRESS_IMA_ADPCM;
			sound.BlockSize = 256;
			unsigned char blocks[256 * 8]{};
			AudioSample sample{};
			AudioSampleInit(&sample);
			sample.Format = &sound;
			sample.Data = reinterpret_cast<char *>(blocks);
			for (int i = 0; i < 32; ++i) {
				sound.Channels = 1 + (i % 2);
				AudioFormatUpdate(&sound);
				sample.Bytes = sizeof(blocks) - 256 + (sound.Channels == 1 ? 7 : 16);
				AudioChannelLock(channel);
				AudioChannelSetSample(channel, &sample);
				int err = AudioChannelStart(channel);
				AudioChannelUnlock(channel);
				if (err != vNO_ERROR) passed = false;
				Sleep(i % 8 == 0 ? 40 : 1);
				AudioChannelLock(channel);
				AudioChannelStop(channel);
				AudioChannelUnlock(channel);
			}
		});
	}
	for (auto & thread : players) thread.join();
	TEST_CHECK(passed && _CrtCheckMemory(), "DirectSound concurrent play/stop/reuse and heap integrity");
	std::puts("  PASS DirectSound endpoint: 128 plays/stops on four reusable concurrent channels");
	{
		AudioServiceGuard guard;
		format.SampleWidth = 3;
		AudioFormatUpdate(&format);
		char pcm[6 * 256]{};
		AudioSample sample{};
		AudioSampleInit(&sample);
		sample.Data = pcm;
		sample.Bytes = sizeof(pcm);
		sample.Format = &format;
		AudioChannelSetSample(channels[0], &sample);
		int err = AudioChannelStart(channels[0]);
		AudioChannelStop(channels[0]);
		TEST_CHECK(err == vNO_ERROR, "Start an aligned 24-bit stereo DirectSound buffer");
	}
	return Test_Event_Channel_Reuse(device);
}
#endif

bool Test_Audio_Streamer_Lifecycle(void)
{
	std::printf("[TEST 7] Audio streamer clean shutdown & no-device Audio_Update...\n");

	Audio_Update();
	InitAudioTimer();
	TEST_CHECK(AudioStreamerInit() == 1, "AudioStreamerInit failed");
	Sleep(20);
	TimeStamp t0 = AudioGetTime();
	AudioStreamerDeinit();
	TimeStamp elapsed = AudioGetTime() - t0;
	TEST_CHECK(elapsed < 500, "AudioStreamerDeinit stalled longer than 500 ms");

	std::printf("  PASS\n");
	return true;
}

class ComMapProbe : public ATL::CComObjectRoot, public ISupportErrorInfo, public IPersist {
public:
	BEGIN_COM_MAP(ComMapProbe)
		COM_INTERFACE_ENTRY(IPersist)
		COM_INTERFACE_ENTRY(ISupportErrorInfo)
	END_COM_MAP()

	STDMETHOD(GetClassID)(CLSID *) override { return E_NOTIMPL; }
	STDMETHOD(InterfaceSupportsErrorInfo)(REFIID) override { return S_FALSE; }

	inline static int destructions = 0;
	~ComMapProbe() { ++destructions; }
};

bool Test_Com_Map_Identity_And_Lifetime(void)
{
	std::printf("[TEST 8] COM map identity and reference ownership...\n");
	using Object = ATL::CComObject<ComMapProbe>;
	LONG initial_locks = _Module.m_nLockCnt;
	int initial_destructions = ComMapProbe::destructions;
	Object * object = nullptr;
	TEST_CHECK(Object::CreateInstance(&object) == S_OK && object, "CreateInstance failed");
	TEST_CHECK(_Module.m_nLockCnt == initial_locks + 1, "New object must lock the module");

	IPersist * first = object;
	ISupportErrorInfo * second = object;
	IUnknown * identity = object->GetUnknown();
	TEST_CHECK(ComMapProbe::destructions == initial_destructions && identity == first,
		"GetUnknown must borrow the first mapped interface");
	TEST_CHECK(identity->AddRef() == 1, "GetUnknown must leave the initial reference count at zero");

	void * result = nullptr;
	TEST_CHECK(identity->QueryInterface(IID_ISupportErrorInfo, &result) == S_OK && result == second,
		"QueryInterface must adjust the pointer to the second interface");
	TEST_CHECK(second->QueryInterface(IID_IUnknown, &result) == S_OK && result == identity,
		"IUnknown identity must match through both interfaces");
	TEST_CHECK(identity->QueryInterface(IID_IStream, &result) == E_NOINTERFACE && result == nullptr,
		"Unsupported interface must clear the output");
	TEST_CHECK(second->QueryInterface(IID_IPersist, nullptr) == E_POINTER, "Null output must return E_POINTER");

	TEST_CHECK(identity->Release() == 2, "IUnknown query must own one reference");
	TEST_CHECK(second->Release() == 1, "Second interface must share the reference count");
	TEST_CHECK(identity->Release() == 0 && ComMapProbe::destructions == initial_destructions + 1,
		"Final release must destroy the object");
	TEST_CHECK(_Module.m_nLockCnt == initial_locks, "Destroying the object must release its module lock");
	std::printf("  PASS\n");
	return true;
}


#ifdef RA2_MODERN_BUILD
bool Test_Sidebar_Rows()
{
	std::printf("[TEST 12] Sidebar visible rows and button ownership...\n");
	auto scenario = std::make_unique<ScenarioClass>();
	Scen = scenario.get();
	const Rect saved = SidebarRect;
	struct Layout { int width, height, rows; };
	for (const auto layout : {Layout{800, 600, 6}, {3840, 2160, 29}, {6144, 2560, 29}, {640, 180, 0}}) {
		SidebarRect = Rect(layout.width - 168, 158, 168, layout.height - 158);
		for (int side = 0; side < 3; ++side) {
			Scen->PlayerSideIndex = side;
			Map.SetControlSpacing();
			TEST_CHECK(Map.Max_Visible() == layout.rows && Map.GetVisibleCameoCount() == 2 * layout.rows,
				"Visible row and button counts fit the tab");
			for (int tab = 0; tab < SidebarClass::STRIPS; ++tab) {
				auto &buttons = SidebarClass::StripClass::SelectButton;
				auto &strip = Map.Column[tab];
				strip.Init_IO(tab);
				for (int i = 0; i < 2 * layout.rows; ++i) {
					const auto &button = buttons[60 * tab + i];
					TEST_CHECK(button.Strip == &strip && button.Index == i, "Button belongs to its tab and slot");
				}
				TEST_CHECK(!buttons[60 * tab + 58].Strip && !buttons[60 * tab + 59].Strip,
					"The scrolling row remains outside the clickable slots");
			}
		}
	}
	SidebarRect = saved;
	Scen = nullptr;
	return true;
}

bool Test_Save_Compression()
{
	std::printf("[TEST 13] Save compression across full blocks and a short final block...\n");
	std::vector<unsigned char> bytes(2 * CStreamClass::BUFFER_SIZE + 37);
	uint32_t state = 1;
	for (auto &b : bytes) {
		state = state * 1664525u + 1013904223u;
		b = static_cast<unsigned char>(state >> 24);
	}
	IStreamPtr backing;
	TEST_CHECK(CreateStreamOnHGlobal(nullptr, TRUE, &backing) == S_OK, "Create compression backing stream");
	{
		CStreamClass writer;
		TEST_CHECK(writer.Link_Stream(backing) == S_OK && writer.Write(bytes.data(), 17, nullptr) == S_OK &&
			writer.Write(bytes.data() + 17, static_cast<ULONG>(bytes.size() - 17), nullptr) == S_OK &&
			writer.Unlink_Stream(nullptr) == S_OK, "Write and flush incompressible blocks");
	}
	TEST_CHECK(_CrtCheckMemory(), "Heap after compressor destruction");
	TEST_CHECK(backing->Seek({}, STREAM_SEEK_SET, nullptr) == S_OK, "Rewind compressed data");
	CStreamClass reader;
	std::vector<unsigned char> decoded(bytes.size());
	ULONG count = 0;
	TEST_CHECK(reader.Link_Stream(backing) == S_OK &&
		reader.Read(decoded.data(), static_cast<ULONG>(decoded.size()), &count) == S_OK &&
		count == decoded.size() && decoded == bytes, "Decode full blocks and the exact tail");
	unsigned char past_end = 0;
	TEST_CHECK(reader.Read(&past_end, 1, &count) != S_OK && count == 0, "No padding after the final byte");
	TEST_CHECK(reader.Unlink_Stream(nullptr) == S_OK && backing->Seek({}, STREAM_SEEK_SET, nullptr) == S_OK,
		"Rewind to the first block header");
	for (int i = 0; i < 2; ++i) {
		ULONG header[2] = {};
		TEST_CHECK(backing->Read(header, sizeof(header), &count) == S_OK && count == sizeof(header) &&
			header[0] > CStreamClass::BUFFER_SIZE && header[1] == CStreamClass::BUFFER_SIZE, "Full blocks expanded");
		LARGE_INTEGER distance = {};
		distance.QuadPart = header[0];
		TEST_CHECK(backing->Seek(distance, STREAM_SEEK_CUR, nullptr) == S_OK, "Advance to next block");
	}
	ULONG compressed = 0, legacy_size = CStreamClass::BUFFER_SIZE;
	TEST_CHECK(backing->Read(&compressed, sizeof(compressed), &count) == S_OK &&
		backing->Write(&legacy_size, sizeof(legacy_size), &count) == S_OK && backing->Seek({}, STREAM_SEEK_SET, nullptr) == S_OK,
		"Use the older full-size header on the short final block");
	TEST_CHECK(reader.Link_Stream(backing) == S_OK && reader.Read(decoded.data(), static_cast<ULONG>(decoded.size()), &count) == S_OK &&
		decoded == bytes && reader.Read(&past_end, 1, &count) != S_OK, "Legacy tail header decodes to its real length");
	return _CrtCheckMemory() != 0;
}

bool Test_Campaign_Save()
{
	std::printf("[TEST 14] Campaign Save_Game, Put_All and structured storage...\n");
	LayerClass layer;
	IStreamPtr layer_stream;
	STATSTG layer_size = {};
	TEST_CHECK(layer.Add(nullptr) && layer.Add(nullptr) && CreateStreamOnHGlobal(nullptr, TRUE, &layer_stream) == S_OK &&
		layer.Save(layer_stream) == S_OK && layer_stream->Stat(&layer_size, STATFLAG_NONAME) == S_OK &&
		layer_size.cbSize.QuadPart == sizeof(int) + 2 * sizeof(ObjectClass *), "Layer slots use native pointer width");
	LayerClass restored;
	TEST_CHECK(layer_stream->Seek({}, STREAM_SEEK_SET, nullptr) == S_OK && restored.Load(layer_stream) == S_OK &&
		restored.Count() == 2 && !restored[0] && !restored[1], "Read native layer slots");
	struct SaveFile {
		char path[MAX_PATH] = {};
		DWORD cookie = 0;
		HRESULT com = CoInitialize(nullptr);
		~SaveFile() {
			if (cookie) CoRevokeClassObject(cookie);
			if (*path) {
				SetFileAttributesA(path, FILE_ATTRIBUTE_NORMAL);
				DeleteFileA(path);
			}
			if (SUCCEEDED(com)) CoUninitialize();
		}
	} file;
	TEST_CHECK(SUCCEEDED(file.com) && GetTempFileNameA(".", "ra2", 0, file.path), "Reserve a unique save file");
	IClassFactoryPtr factory(new TClassFactory<CStreamClass>);
	TEST_CHECK(CoRegisterClassObject(CLSID_CompressStream, factory, CLSCTX_INPROC_SERVER,
		REGCLS_MULTIPLEUSE, &file.cookie) == S_OK, "Register the game compression stream");

	auto scenario = std::make_unique<ScenarioClass>();
	Scen = scenario.get();
	auto rules = std::make_unique<RulesClass>();
	Rule = rules.get();
	auto tactical = std::make_unique<Tactical>();
	auto country = std::make_unique<HouseTypeClass>("TestCountry");
	auto house = std::make_unique<HouseClass>(country.get());
	PlayerPtr = house.get();
	Session.Type = GAME_NORMAL;
	Frame = 0;
	Map.PlayRect = Rect(0, 0, 2, 2);
	TEST_CHECK(Map.Array.Resize(MAP_CELL_W * MAP_CELL_H), "Allocate the cell lookup table");
	std::fill_n(&Map.Array[0], Map.Array.Length(), nullptr);
	Map.CellZoneCount = Map.ZoneCount = 1;
	Map.CellZones = new CellZoneStruct[1]{};
	for (auto &zone : Map.Zones) zone = new unsigned short[1]{};
	VeinholeMonsterClass::Init_Vein_Growth_System(true);
	ListInit(&Voc_StaticSoundListHead);

	IStreamPtr raw;
	STATSTG size = {};
	TEST_CHECK(CreateStreamOnHGlobal(nullptr, TRUE, &raw) == S_OK && Put_All(raw, 0) &&
		raw->Stat(&size, STATFLAG_NONAME) == S_OK && size.cbSize.QuadPart > CStreamClass::BUFFER_SIZE,
		"Write the uncompressed campaign object graph");
	TEST_CHECK(_CrtCheckMemory(), "Heap after Put_All");
	TEST_CHECK(Save_Game(file.path, L"Frame zero", false), "Save a frame-zero campaign");
	TEST_CHECK(_CrtCheckMemory(), "Heap after Save_Game and storage commit");
	CellZoneStruct *zones = Map.CellZones;
	Map.CellZones = nullptr;
	bool overwritten = Save_Game(file.path, L"Incomplete", false);
	Map.CellZones = zones;
	TEST_CHECK(!overwritten, "An unwritable map rejects the replacement save");
	SaveVersionInfo info;
	TEST_CHECK(SetFileAttributesA(file.path, FILE_ATTRIBUTE_READONLY) && Get_Savefile_Info(file.path, &info) &&
		info.Get_Game_Type() == GAME_NORMAL &&
		std::wcscmp(info.Get_Scenario_Description(), L"Frame zero") == 0, "Reopen committed campaign metadata");
	wchar_t name[MAX_PATH];
	IStoragePtr storage;
	IStreamPtr contents;
	TEST_CHECK(MultiByteToWideChar(CP_ACP, 0, file.path, -1, name, MAX_PATH) &&
		StgOpenStorage(name, nullptr, STGM_READ | STGM_SHARE_DENY_WRITE, nullptr, 0, &storage) == S_OK &&
		storage->OpenStream(L"CONTENTS", nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &contents) == S_OK,
		"Open the saved campaign contents read-only");
	CStreamClass reader;
	std::vector<unsigned char> decoded(size.cbSize.LowPart);
	ULONG read = 0;
	TEST_CHECK(reader.Link_Stream(contents) == S_OK &&
		reader.Read(decoded.data(), size.cbSize.LowPart, &read) == S_OK && read == decoded.size(),
		"Read the entire Put_All payload through the game decompressor");
	unsigned char trailer[16];
	LARGE_INTEGER end = {};
	end.QuadPart = -static_cast<LONGLONG>(sizeof(trailer));
	TEST_CHECK(raw->Seek(end, STREAM_SEEK_END, nullptr) == S_OK && raw->Read(trailer, sizeof(trailer), &read) == S_OK &&
		read == sizeof(trailer) && std::memcmp(trailer, decoded.data() + decoded.size() - sizeof(trailer), sizeof(trailer)) == 0 &&
		reader.Read(trailer, 1, &read) != S_OK && reader.Unlink_Stream(nullptr) == S_OK, "Speech and theme end at EOF");
	TEST_CHECK(_CrtCheckMemory(), "Heap after decoding the committed campaign");
	CStreamClass writer;
	TEST_CHECK(writer.Link_Stream(contents) == S_OK, "Link compressor to read-only storage");
	HRESULT denied = writer.Write(decoded.data(), CStreamClass::BUFFER_SIZE, nullptr);
	TEST_CHECK(FAILED(denied) && writer.Write(trailer, sizeof(trailer), nullptr) == denied &&
		writer.Unlink_Stream(nullptr) == denied, "A failed backing write reaches subsequent writes and the final flush");
	TEST_CHECK(writer.Link_Stream(raw) == S_OK && writer.Write(nullptr, 0, &read) == S_OK && read == 0 &&
		writer.Write(trailer, sizeof(trailer), nullptr) == S_OK && writer.Unlink_Stream(nullptr) == S_OK,
		"A new stream starts with a clean writer");
	PlayerPtr = nullptr;
	house.reset();
	country.reset();
	Rule = nullptr;
	Scen = nullptr;
	return true;
}

bool Test_Named_Save_Metadata()
{
	IStoragePtr storage;
	TEST_CHECK(StgCreateDocfile(nullptr, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_DELETEONRELEASE,
		0, &storage) == S_OK, "Create temporary structured storage");
	SaveVersionInfo source;
	char executable[260];
	std::memset(executable, 'x', sizeof(executable) - 1);
	executable[sizeof(executable) - 1] = 0;
	source.Set_Executable_Name(executable);
	source.Set_Scenario_Description(L"Named streams");
	source.Set_Player_House(L"Allies");
	source.Set_Internal_Version(42);
	TEST_CHECK(source.Save(storage) == S_OK, "Write both sets of save metadata");
	IPropertySetStoragePtr properties(storage);
	TEST_CHECK(properties && properties->Delete(FMTID_SummaryInformation) == S_OK, "Keep only legacy named streams");
	SaveVersionInfo restored;
	TEST_CHECK(restored.Load(storage) == S_OK && restored.Get_Internal_Version() == 42 &&
		std::wcscmp(restored.Get_Scenario_Description(), L"Named streams") == 0 &&
		std::wcscmp(restored.Get_Player_House(), L"Allies") == 0 &&
		std::strcmp(restored.Get_Executable_Name(), executable) == 0, "Read named UTF-16 streams and full executable name");
	IStreamPtr truncated;
	TEST_CHECK(storage->OpenStream(Stream_Name_From_ID(PIDSI_PLAYER_HOUSE), nullptr,
		STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &truncated) == S_OK, "Open the house-name stream");
	ULARGE_INTEGER one = {};
	one.QuadPart = 1;
	TEST_CHECK(truncated->SetSize(one) == S_OK, "Truncate the final UTF-16 character");
	truncated.Release();
	TEST_CHECK(FAILED(restored.Load(storage)) && std::wcscmp(restored.Get_Player_House(), L"Allies") == 0,
		"Short metadata leaves the last good values intact");
	return true;
}

bool Test_Packed_Wide_Strings(void)
{
	std::printf("[TEST 9] Packed lobby names...\n");
	unsigned char encoded[] = {0xc1, 0x80, 0x88, 0x82, 0xb0, 0x88, 0x80, 0xa2,
	                           0x80, 0x8a, 0x81, 0xb0, 0x84, 0x80, 0x80, 0};
	Wstring packed = Wide_To_7_Bit(WideWstring(L"ABCDEF"));
	TEST_CHECK(packed.length() + 1 == sizeof(encoded), "Packed name length");
	TEST_CHECK(std::memcmp(packed.get(), encoded, sizeof(encoded)) == 0, "Packed name representation");
	wchar_t bounded[8] = {};
	bounded[7] = 0x1234;
	TEST_CHECK(Bit_Unstuff_String(encoded, bounded, 7) == 7, "Decoder word count includes terminator");
	TEST_CHECK(std::wcscmp(bounded, L"ABCDEF") == 0 && bounded[7] == 0x1234, "Decoder crossed word boundary");
	TEST_CHECK(Bit_Unstuff_String(encoded, bounded, 2) == 2 && bounded[0] == L'A' && bounded[1] == 0,
		"Short output must be terminated");
	TEST_CHECK(Bit_Unstuff_String(nullptr, nullptr, 0) == 0, "Zero capacity must not access either buffer");
	TEST_CHECK(Wide_From_7_Bit(Wstring()).length() == 0, "Empty packed input");
	for (wchar_t const * value : {L"", L"A", L"A\u6c34\u03a9", L"ABCDEFG"}) {
		TEST_CHECK(Wide_From_7_Bit(Wide_To_7_Bit(WideWstring(value))) == value, "Packed name round trip");
	}
	std::printf("  PASS\n");
	return true;
}

class MockDirectSoundBuffer final : public IDirectSoundBuffer
{
public:
	LONG lastVolume = 0;
	LONG lastPan = 0;
	DWORD lastFreq = 0;

	STDMETHOD(QueryInterface)(REFIID, LPVOID * out) override { if (out) *out = nullptr; return E_NOINTERFACE; }
	STDMETHOD_(ULONG, AddRef)() override { return 1; }
	STDMETHOD_(ULONG, Release)() override { return 1; }
	STDMETHOD(GetCaps)(LPDSBCAPS) override { return DS_OK; }
	STDMETHOD(GetCurrentPosition)(LPDWORD p, LPDWORD w) override { if (p) *p = 0; if (w) *w = 0; return DS_OK; }
	STDMETHOD(GetFormat)(LPWAVEFORMATEX, DWORD, LPDWORD) override { return DS_OK; }
	STDMETHOD(GetVolume)(LPLONG v) override { if (v) *v = lastVolume; return DS_OK; }
	STDMETHOD(GetPan)(LPLONG p) override { if (p) *p = lastPan; return DS_OK; }
	STDMETHOD(GetFrequency)(LPDWORD f) override { if (f) *f = lastFreq; return DS_OK; }
	STDMETHOD(GetStatus)(LPDWORD s) override { if (s) *s = 0; return DS_OK; }
	STDMETHOD(Initialize)(LPDIRECTSOUND, LPCDSBUFFERDESC) override { return DS_OK; }
	STDMETHOD(Lock)(DWORD, DWORD, LPVOID *, LPDWORD, LPVOID *, LPDWORD, DWORD) override { return DSERR_GENERIC; }
	STDMETHOD(Play)(DWORD, DWORD, DWORD) override { return DS_OK; }
	STDMETHOD(SetCurrentPosition)(DWORD) override { return DS_OK; }
	STDMETHOD(SetFormat)(LPCWAVEFORMATEX) override { return DS_OK; }
	STDMETHOD(SetVolume)(LONG v) override { lastVolume = v; return DS_OK; }
	STDMETHOD(SetPan)(LONG p) override { lastPan = p; return DS_OK; }
	STDMETHOD(SetFrequency)(DWORD f) override { lastFreq = f; return DS_OK; }
	STDMETHOD(Stop)() override { return DS_OK; }
	STDMETHOD(Unlock)(LPVOID, DWORD, LPVOID, DWORD) override { return DS_OK; }
	STDMETHOD(Restore)() override { return DS_OK; }
};

bool Test_Audio_Random_Isolation()
{
	std::printf("[TEST 15] AudioRandomPick private PRNG isolation vs Randomizer::Global...\n");
	struct Random2Probe : Random2Class {
		using Random2Class::Index1;
		using Random2Class::Index2;
		using Random2Class::Table;
	};
	struct GlobalRngScope {
		Random2Class saved = Randomizer::Global;
		~GlobalRngScope() { Randomizer::Global = saved; }
	} rngScope;

	Randomizer::Global = Random2Class(0x13579BDFu);
	Random2Class expected(0x13579BDFu);

	AudioChannelDriver mockDrv{};
	mockDrv.lock = mockDrv.unlock = [](AudioChannel *) { return vNO_ERROR; };
	AudioDevice dev{};
	dev.driver = &mockDrv;
	ListInit(&dev.channelList);
	LockInit(&dev.channelAccess);

	AudioCacheItem items[4]{};
	for (auto & item : items) {
		AudioSampleInit(&item.sample);
	}
	AudioEventClass eclass{};
	eclass.Control = AUDIO_EVENT_CTRL_RANDOM | AUDIO_EVENT_CTRL_LOOP;
	eclass.MinDelay = 40;
	eclass.MaxDelay = 80;
	eclass.NumSamples = 4;
	eclass.SamplesOK = 1;

	std::atomic<bool> go{false};
	std::atomic<bool> workersOk{true};
	std::vector<std::thread> workers;
	for (int t = 0; t < 4; ++t) {
		workers.emplace_back([&]() {
			AudioEvent ev{};
			ev.eclass = &eclass;
			for (int k = 0; k < 4; ++k) {
				ev.item[k] = &items[k];
				ev.sequence[k] = k;
			}
			ev.numItems = 4;
			ev.numSequence = 4;
			AudioChannel ch{};
			ch.Device = &dev;
			ch.driver = &mockDrv;
			ch.Data = &ev;
			while (!go.load(std::memory_order_acquire)) {
			}
			for (int i = 0; i < 4000; ++i) {
				AudioServiceGuard guard;
				if (audioEventNextSample(&ch) != vNO_ERROR) {
					workersOk.store(false, std::memory_order_relaxed);
				}
				if (ev.delay < 40u || ev.delay > 80u) {
					workersOk.store(false, std::memory_order_relaxed);
				}
			}
		});
	}
	go.store(true, std::memory_order_release);

	auto const & globalProbe = static_cast<Random2Probe const &>(Randomizer::Global);
	auto const & expectedProbe = static_cast<Random2Probe const &>(expected);
	bool sequenceExact = true;
	for (int i = 0; i < 10000; ++i) {
		int const actual = Randomizer::Global(-500, 500);
		int const ref = expected(-500, 500);
		if (actual != ref ||
			globalProbe.Index1 < 0 || globalProbe.Index1 >= 250 ||
			globalProbe.Index2 < 0 || globalProbe.Index2 >= 250) {
			sequenceExact = false;
			break;
		}
	}
	for (auto & th : workers) {
		th.join();
	}

	TEST_CHECK(workersOk.load() && sequenceExact, "Concurrent audioEventNextSample raced or perturbed Randomizer::Global");
	TEST_CHECK(globalProbe.Index1 == expectedProbe.Index1 &&
		globalProbe.Index2 == expectedProbe.Index2 &&
		std::memcmp(globalProbe.Table, expectedProbe.Table, sizeof(expectedProbe.Table)) == 0,
		"Randomizer::Global internal state diverged under audio PRNG load");
	TEST_CHECK(_CrtCheckMemory(), "Heap valid after concurrent AudioRandomPick stress");
	std::printf("  PASS\n");
	return true;
}

bool Test_VQA_Audio_X64_And_Timer_Sync()
{
	std::printf("[TEST 16] VQA Open_Audio_Handler native param size, TIME_KILL_SYNCHRONOUS & SND bounds...\n");
	TEST_CHECK(sizeof(AhandleInitParams) == (sizeof(void *) == 8 ? 24u : 16u),
		"Unexpected AhandleInitParams size");

	struct MainDeviceScope {
		AudioDevice * saved = AudioMainDevice;
		AudioDevice dummy{};
		MainDeviceScope() {
			if (!AudioMainDevice) {
				ListInit(&dummy.channelList);
				LockInit(&dummy.channelAccess);
				LockInit(&dummy.lock);
				AudioMainDevice = &dummy;
			}
		}
		~MainDeviceScope() { AudioMainDevice = saved; }
	} devScope;

	for (int iter = 0; iter < 16; ++iter) {
		auto vqap = std::make_unique<VQAHandleP>();
		std::memset(vqap.get(), 0, sizeof(VQAHandleP));
		std::vector<unsigned char> audBuf(8192, 0);
		std::vector<unsigned char> tempBuf(4096, 0);
		std::vector<unsigned char> hmiBuf(2048, 0);
		bool isLoaded[4] = {};
		short repeats[4] = {};

		vqap->AudioHandleIndex = -1;
		vqap->SampleRate = 22050;
		vqap->Channels = 2;
		vqap->BitsPerSample = 16;
		vqap->FrameRate = 15;
		vqap->Config.FrameRate = 15;
		vqap->Config.AudioRate = -1;
		vqap->Config.Volume = 0x7FFF;
		vqap->Config.HMIBufSize = 2048;
		vqap->Config.AudioBufSize = 8192;
		vqap->Config.OptionFlags = VQAOPTF_AUDIO;
		vqap->Config.AudioHandler = Stream_Audio_Handler;
		vqap->Audio.Buffer = audBuf.data();
		vqap->Audio.TempBuf = tempBuf.data();
		vqap->Audio.TempBufSize = static_cast<unsigned long>(tempBuf.size());
		vqap->Audio.HMIBuffer = hmiBuf.data();
		vqap->Audio.IsLoaded = isLoaded;
		vqap->Audio.BlockRepeats = repeats;
		vqap->Audio.NumAudBlocks = 4;

		TEST_CHECK(VQA_OpenAudio(vqap.get()) == VQAERR_NONE, "VQA_OpenAudio rejected native AhandleInitParams");
		TEST_CHECK((vqap->Audio.Flags & VQAAUDF_MODLOCKED) != 0, "VQA_OpenAudio must set VQAAUDF_MODLOCKED");
		Sleep((iter % 4 == 0) ? 18 : 2);
		VQA_CloseAudio(vqap.get());
		TEST_CHECK((vqap->Audio.Flags & VQAAUDF_MODLOCKED) == 0, "VQA_CloseAudio must clear VQAAUDF_MODLOCKED");
		std::memset(vqap.get(), 0xFE, sizeof(VQAHandleP));
		vqap.reset();
	}
	Sleep(25);
	TEST_CHECK(_CrtCheckMemory(), "Heap valid after rapid VQA timer open/close cycles");

	// Verify second VQA open failure cannot close or touch the first movie's active slot,
	// and failed VQA_StartAudio does not set VQAAUDF_ISPLAYING.
	{
		auto initMovie = [](VQAHandleP & m, unsigned char * ab, unsigned char * tb, unsigned char * hb, bool * il, short * br) {
			std::memset(&m, 0, sizeof(VQAHandleP));
			m.SampleRate = 22050;
			m.Channels = 2;
			m.BitsPerSample = 16;
			m.FrameRate = 15;
			m.Config.FrameRate = 15;
			m.Config.AudioRate = -1;
			m.Config.Volume = 0x7FFF;
			m.Config.HMIBufSize = 2048;
			m.Config.AudioBufSize = 8192;
			m.Config.OptionFlags = VQAOPTF_AUDIO;
			m.Config.AudioHandler = Stream_Audio_Handler;
			m.Audio.Buffer = ab;
			m.Audio.TempBuf = tb;
			m.Audio.TempBufSize = 4096;
			m.Audio.HMIBuffer = hb;
			m.Audio.IsLoaded = il;
			m.Audio.BlockRepeats = br;
			m.Audio.NumAudBlocks = 4;
		};
		std::vector<unsigned char> ab1(8192, 0), tb1(4096, 0), hb1(2048, 0);
		std::vector<unsigned char> ab2(8192, 0), tb2(4096, 0), hb2(2048, 0);
		bool il1[4] = {}, il2[4] = {};
		short br1[4] = {}, br2[4] = {};
		VQAHandleP movie1{}, movie2{}, movie3{};
		initMovie(movie1, ab1.data(), tb1.data(), hb1.data(), il1, br1);
		initMovie(movie2, ab2.data(), tb2.data(), hb2.data(), il2, br2);
		initMovie(movie3, ab2.data(), tb2.data(), hb2.data(), il2, br2);

		TEST_CHECK(VQA_OpenAudio(&movie1) == VQAERR_NONE && movie1.AudioHandleIndex == 0,
			"Primary VQA movie must acquire slot 0");
		TEST_CHECK(movie2.AudioHandleIndex == 0 && VQA_OpenAudio(&movie2) == VQAERR_AUDIO &&
			movie2.AudioHandleIndex == -1,
			"Second VQA movie must fail cleanly and mark AudioHandleIndex unowned");
		movie2.AudioHandleIndex = 0;
		VQA_StopAudio(&movie2);
		VQA_CloseAudio(&movie2);
		TEST_CHECK(VQA_OpenAudio(&movie3) == VQAERR_AUDIO,
			"Failed second VQA movie cleanup must NOT close primary movie's active slot 0");

		VQA_StartAudio(&movie1);
		TEST_CHECK((movie1.Audio.Flags & VQAAUDF_ISPLAYING) == 0,
			"VQA_StartAudio without DirectSound buffer must not set VQAAUDF_ISPLAYING");
		VQA_CloseAudio(&movie1);

		TEST_CHECK(VQA_OpenAudio(&movie3) == VQAERR_NONE,
			"Slot 0 must become reusable after actual owner closes");
		VQA_CloseAudio(&movie3);
	}

	// Verify Load_SND0/1/2 reject oversized/truncated chunks and overrunning ZAP bitstreams.
	{
		VQAHandleP vqap{};
		std::vector<unsigned char> audBuf(512 + 32, 0xA5);
		std::vector<unsigned char> tempBuf(256 + 32, 0x5A);
		bool isLoaded[2] = {};
		vqap.BitsPerSample = 16;
		vqap.Channels = 1;
		vqap.Config.OptionFlags = VQAOPTF_AUDIO;
		vqap.Config.AudioBufSize = 512;
		vqap.Config.HMIBufSize = 256;
		vqap.Audio.Buffer = audBuf.data() + 16;
		vqap.Audio.TempBuf = tempBuf.data() + 16;
		vqap.Audio.TempBufSize = 256;
		vqap.Audio.IsLoaded = isLoaded;
		vqap.Audio.NumAudBlocks = 2;
		vqap.Config.StreamHandler = [](VQAHandle *, long action, void * buf, long nbytes) -> long {
			if (action == VQACMD_READ && buf && nbytes == static_cast<long>(sizeof(ZAPHeader))) {
				ZAPHeader hdr{4096, 1024};
				std::memcpy(buf, &hdr, sizeof(hdr));
				return 0;
			}
			return 0;
		};

		TEST_CHECK(RA2_VQA_LoadAudioChunk(0, &vqap, 2048) == VQAERR_NOBUFFER, "Load_SND0 must reject oversized chunk");
		TEST_CHECK(RA2_VQA_LoadAudioChunk(1, &vqap, 2) == VQAERR_READ, "Load_SND1 must reject chunk smaller than ZAPHeader");
		TEST_CHECK(RA2_VQA_LoadAudioChunk(1, &vqap, 1028) == VQAERR_NOBUFFER, "Load_SND1 must reject oversized ZAP chunk");
		TEST_CHECK(RA2_VQA_LoadAudioChunk(2, &vqap, 1024) == VQAERR_NOBUFFER, "Load_SND2 must reject oversized ADPCM chunk");

		// Raw SND1 (UnCompSize == CompSize == 64) with iffsize=36 (only 32 payload bytes) must fail.
		vqap.Config.StreamHandler = [](VQAHandle *, long action, void * buf, long nbytes) -> long {
			if (action == VQACMD_READ && buf && nbytes == static_cast<long>(sizeof(ZAPHeader))) {
				ZAPHeader hdr{64, 64};
				std::memcpy(buf, &hdr, sizeof(hdr));
				return 0;
			}
			if (action == VQACMD_READ && buf && nbytes > 0) {
				std::memset(buf, 0x80, static_cast<size_t>(nbytes));
				return 0;
			}
			return 0;
		};
		TEST_CHECK(RA2_VQA_LoadAudioChunk(1, &vqap, 36) == VQAERR_READ,
			"Load_SND1 must reject raw ZAP chunk when iffsize payload is smaller than CompSize");

		// Compressed SND1 claiming CompSize=4 whose ZAP opcode requests a 32-byte raw packet must fail bounded decode.
		vqap.Config.StreamHandler = [](VQAHandle *, long action, void * buf, long nbytes) -> long {
			if (action == VQACMD_READ && buf && nbytes == static_cast<long>(sizeof(ZAPHeader))) {
				ZAPHeader hdr{128, 4};
				std::memcpy(buf, &hdr, sizeof(hdr));
				return 0;
			}
			if (action == VQACMD_READ && buf && nbytes > 0) {
				std::memset(buf, 0x9F, static_cast<size_t>(nbytes)); // op=2, sub=31 -> 32-byte literal packet > CompSize=4
				return 0;
			}
			return 0;
		};
		TEST_CHECK(RA2_VQA_LoadAudioChunk(1, &vqap, 40) == VQAERR_READ,
			"Load_SND1 must reject ZAP bitstream that reads past CompSize");

		// Valid overlapping SND1 (UnCompSize=512 == AudioBufSize, CompSize=8 -> RLE of 0x81) must decode cleanly.
		vqap.Audio.AudBufPos = 0;
		vqap.Config.StreamHandler = [](VQAHandle *, long action, void * buf, long nbytes) -> long {
			if (action == VQACMD_READ && buf && nbytes == static_cast<long>(sizeof(ZAPHeader))) {
				ZAPHeader hdr{512, 9};
				std::memcpy(buf, &hdr, sizeof(hdr));
				return 0;
			}
			if (action == VQACMD_READ && buf && nbytes >= 9) {
				auto * p = static_cast<unsigned char *>(buf);
				p[0] = 0xA1; // op=2, small delta +1 -> 0x81 (1 byte output)
				for (int k = 1; k <= 8; ++k) {
					p[k] = 0xFF; // op=3, RLE 64 bytes of prev (0x81)
				}
				return 0;
			}
			return 0;
		};
		TEST_CHECK(RA2_VQA_LoadAudioChunk(1, &vqap, 14) == VQAERR_NONE && vqap.Audio.AudBufPos == 512 &&
			vqap.Audio.Buffer[0] == 0x81 && vqap.Audio.Buffer[511] == 0x81,
			"Valid overlapping Load_SND1 ZAP chunk failed to decode cleanly");

		for (int g = 0; g < 16; ++g) {
			TEST_CHECK(audBuf[g] == 0xA5 && audBuf[512 + 16 + g] == 0xA5 &&
				tempBuf[g] == 0x5A && tempBuf[256 + 16 + g] == 0x5A, "Load_SND guard bytes clobbered");
		}
	}

	std::printf("  PASS\n");
	return true;
}

bool Test_AudioLevel_Concurrency_And_Update_Clamp()
{
	std::printf("[TEST 17] Concurrent AudioLevel/Focus guards & out-of-range audioUpdate clamping...\n");
	InitAudioTimer();

	AudioDevice dev{};
	dev.driver = AudioSystemDSD->driver;
	dev.DefaultFormat.Channels = 2;
	dev.DefaultFormat.SampleWidth = 2;
	dev.DefaultFormat.Rate = 22050;
	ListInit(&dev.channelList);
	LockInit(&dev.channelAccess);
	AudioAttribsInit(&dev.Attribs);
	dev.deviceHandler = [](AudioDevice *) { return vNO_ERROR; };

	TEST_CHECK(AudioSystemDSD->driver->update(nullptr) == ERROR_CODE_FAIL, "audioUpdate(nullptr) must fail cleanly");
	AudioChannel * chan = audioChannelCreate(&dev);
	TEST_CHECK(chan != nullptr, "Create channel for audioUpdate clamp test");
	TEST_CHECK(AudioSystemDSD->driver->update(chan) == ERROR_CODE_FAIL, "audioUpdate with null dsbuf must fail cleanly");

	MockDirectSoundBuffer mockBuf;
	RA2_BindChannelTestBuffer(chan, &mockBuf);

	chan->attribs.VolumeLevel.level = -500 << AUDIO_LEVEL_SCALE;
	chan->attribs.PanPosition.level = -500 << AUDIO_LEVEL_SCALE;
	TEST_CHECK(AudioSystemDSD->driver->update(chan) == vNO_ERROR, "audioUpdate negative clamp call");
	TEST_CHECK(mockBuf.lastVolume == -10000 && mockBuf.lastPan == -10000,
		"Negative volume/pan must clamp to -10000 dB / full left");

	chan->attribs.VolumeLevel.level = 0x6000 << AUDIO_LEVEL_SCALE;
	chan->attribs.PanPosition.level = 0x6000 << AUDIO_LEVEL_SCALE;
	TEST_CHECK(AudioSystemDSD->driver->update(chan) == vNO_ERROR, "audioUpdate >0x4000 clamp call");
	TEST_CHECK(mockBuf.lastVolume == 0 && mockBuf.lastPan == 10000,
		">0x4000 volume/pan must clamp to 0 dB / full right");

	AudioLevelSet(&chan->attribs.VolumeLevel, 0x9000);
	AudioLevelUpdate(&chan->attribs.VolumeLevel);
	AudioLevelSet(&chan->attribs.PanPosition, 0x9000);
	AudioLevelUpdate(&chan->attribs.PanPosition);
	TEST_CHECK(AudioSystemDSD->driver->update(chan) == vNO_ERROR && mockBuf.lastVolume == 0 && mockBuf.lastPan == 10000,
		"AudioLevelSet(>0x7FFF) must saturate instead of wrapping negative");

	chan->attribs.VolumeLevel.level = AUDIO_LEVEL_MAX << AUDIO_LEVEL_SCALE;
	chan->attribs.PanPosition.level = AUDIO_PAN_CENTER << AUDIO_LEVEL_SCALE;
	TEST_CHECK(AudioSystemDSD->driver->update(chan) == vNO_ERROR && mockBuf.lastVolume == 0 && mockBuf.lastPan == 0,
		"Max volume and center pan must map to 0 dB / 0 pan");

	RA2_BindChannelTestBuffer(chan, nullptr);
	audioChannelDestroy(chan);

	// Stress concurrent AudioLevel mutations + AudioLoseFocus/AudioRegainFocus vs AUD_service_attribs.
	struct AttribsScope {
		AudioAttribs ** groups[8] = {&Audio_Global_Levels, &AudioSoundAttribs, &AudioScoreAttribs, &AudioVoiceAttribs,
			&AudioFadeAttribs, &AudioGroupAttribs1, &AudioGroupAttribs2, &Audio_CompressionAttribs};
		AudioAttribs local[8]{};
		AudioAttribs * saved[8]{};
		AttribsScope() {
			for (int i = 0; i < 8; ++i) {
				saved[i] = *groups[i];
				AudioAttribsInit(&local[i]);
				*groups[i] = &local[i];
			}
		}
		~AttribsScope() {
			for (int i = 0; i < 8; ++i) {
				*groups[i] = saved[i];
			}
		}
	} attribsScope;

	std::atomic<bool> stop{false};
	std::thread servicer([&]() {
		while (!stop.load(std::memory_order_relaxed)) {
			AudioServiceGuard guard;
			AUD_service_attribs(&dev);
		}
	});
	std::vector<std::thread> mutators;
	for (int t = 0; t < 4; ++t) {
		mutators.emplace_back([&, t]() {
			for (int i = 0; i < 2500; ++i) {
				AudioLevel * lvl = &attribsScope.local[(i + t) & 7].VolumeLevel;
				AudioLevelSetDuration(lvl, (i & 3) ? 50 : 0, AUDIO_LEVEL_MAX);
				AudioLevelSet(lvl, (i * 129) & 0x7FFF);
				AudioLevelAdjust(lvl, (i * 73) & 0x3FFF);
				AudioLevelForce(lvl);
				(void)AudioLevelGetVal(lvl);
				if ((i & 31) == 0) {
					AudioLoseFocus();
					AudioRegainFocus();
				}
			}
		});
	}
	for (auto & th : mutators) {
		th.join();
	}
	stop.store(true, std::memory_order_relaxed);
	servicer.join();

	TEST_CHECK(_CrtCheckMemory(), "Heap valid after concurrent AudioLevel/Focus stress");
	std::printf("  PASS\n");
	return true;
}

bool Test_Vox_Bounds_Pending_And_AuxStream()
{
	std::printf("[TEST 18] VoxClass name bound, priority clamp, PendingSpeech release & Aux_Stream_Init...\n");

	char longName[128];
	std::memset(longName, 'V', sizeof(longName) - 1);
	longName[sizeof(longName) - 1] = '\0';
	VoxClass longVox(longName);
	TEST_CHECK(std::strlen(longVox.Name) == sizeof(longVox.Name) - 1 && longVox.Name[sizeof(longVox.Name) - 1] == '\0',
		"VoxClass constructor failed to bound Name copy");
	TEST_CHECK(std::strcmp(Vox_Name(VOX_NONE), "<none>") == 0 &&
		std::strcmp(Vox_Name(static_cast<VoxType>(-42)), "<none>") == 0,
		"Vox_Name failed to reject negative indices");

	struct SpeechQueueScope {
		ListHead savedIntr = Vox_QueuedInterrupts;
		ListHead savedCrit = Vox_CriticalSpeechQueue;
		ListHead savedPri[4];
		int savedInit = Vox_SpeechQueuesInitialized;
		int savedId = Vox_NextSpeechId;
		SpeechQueueScope() {
			for (int i = 0; i < 4; ++i) {
				savedPri[i] = Vox_SpeechQueuesByPriority[i];
				ListInit(&Vox_SpeechQueuesByPriority[i]);
			}
			ListInit(&Vox_QueuedInterrupts);
			ListInit(&Vox_CriticalSpeechQueue);
			Vox_SpeechQueuesInitialized = 1;
		}
		~SpeechQueueScope() {
			Flush_Speech();
			Vox_QueuedInterrupts = savedIntr;
			Vox_CriticalSpeechQueue = savedCrit;
			for (int i = 0; i < 4; ++i) {
				Vox_SpeechQueuesByPriority[i] = savedPri[i];
			}
			Vox_SpeechQueuesInitialized = savedInit;
			Vox_NextSpeechId = savedId;
		}
	} queueScope;

	VoxClass voxNeg("VoxTestNegPri");
	VoxClass voxBig("VoxTestBigPri");
	Speech_Enqueue(&voxNeg, 1, -77);
	Speech_Enqueue(&voxBig, 1, 999);
	TEST_CHECK(ListFirstItem(&Vox_SpeechQueuesByPriority[0]) != nullptr &&
		ListFirstItem(&Vox_SpeechQueuesByPriority[3]) != nullptr,
		"Out-of-range speech priorities must clamp to [0..3]");
	Flush_Speech();
	TEST_CHECK(voxNeg.State == 2 && voxBig.State == 2 && _CrtCheckMemory(),
		"Flushing clamped priority items must restore State=2 and keep heap valid");

	// PendingSpeech replacement and critical-queue preemption must release node and reset State=2.
	VoxClass voxLow("VoxTestPendingLow");
	VoxClass voxMid("VoxTestPendingMid");
	VoxClass voxCrit("VoxTestPendingCrit");
	Speech_Enqueue(&voxLow, 0, 0);
	TEST_CHECK(voxLow.State == 1, "Initial pending speech must enter State=1");
	Speech_Enqueue(&voxMid, 0, 2);
	TEST_CHECK(voxLow.State == 2 && voxMid.State == 1,
		"Replacing Vox_PendingSpeech must release and reset superseded Vox to State=2");

	// Preempt pending speech via Speak_AI critical queue when device + streamer exist.
	InitAudioTimer();
	TEST_CHECK(AudioStreamerInit() == 1, "Init streamer for Aux_Stream_Init and Speak_AI test");
	{
		AudioChannelDriver mockDrv{};
		mockDrv.lock = mockDrv.unlock = mockDrv.start = mockDrv.stop = mockDrv.pause = mockDrv.resume =
			[](AudioChannel *) { return vNO_ERROR; };
		AudioDevice mockDev{};
		mockDev.driver = &mockDrv;
		mockDev.maxChannels = 8;
		ListInit(&mockDev.channelList);
		LockInit(&mockDev.channelAccess);
		AudioAttribsInit(&mockDev.Attribs);
		AudioChannel ch1{}, ch2{};
		ch1.driver = ch2.driver = &mockDrv;
		ch1.frameTime = ch2.frameTime = 250;
		ch1.bufferTime = ch2.bufferTime = 1000;
		audioChannelMakeStandard(&ch1);
		audioChannelMakeStandard(&ch2);
		audioAddChannel(&mockDev, &ch1);
		audioAddChannel(&mockDev, &ch2);

		AudioDevice * savedMain = AudioMainDevice;
		AudioStreamer * savedSpeech = Vox_SpeechStreamer;
		AudioStreamer * savedTaunt = Vox_TauntStreamer;
		bool savedQuiet = Debug_Quiet;
		AudioMainDevice = &mockDev;
		Vox_SpeechStreamer = nullptr;
		Vox_TauntStreamer = nullptr;
		Debug_Quiet = false;

		// Aux_Stream_Init with Vox_SpeechStreamer == NULL must succeed and bind Vox_TauntStreamer.
		TEST_CHECK(Aux_Stream_Init() == 1 && Vox_TauntStreamer != nullptr,
			"Aux_Stream_Init must succeed when Vox_SpeechStreamer is NULL");
		TEST_CHECK(ch1.GroupAttribs == AudioVoiceAttribs && ch1.FadeAttribs == AudioGroupAttribs2,
			"Aux_Stream_Init must assign voice/fade attribs to Vox_TauntStreamer");

		Vox_SpeechStreamer = AudioStreamerCreate(&mockDev, SECONDS(7));
		TEST_CHECK(Vox_SpeechStreamer != nullptr, "Create temporary speech streamer");

		// Verify per-stream lock independence and PlayIndex busy deferral when streamer is locked.
		AudioStreamerLock(Vox_SpeechStreamer);
		VoxClass voxDeferred("VoxTestDeferred");
		int const deferredIdx = Vox_From_Name(voxDeferred.Name);
		TEST_CHECK(deferredIdx >= 0, "Register deferred Vox");
		VoxClass::PlayIndex(deferredIdx, 1, 1);
		TEST_CHECK(voxDeferred.State == 1, "PlayIndex must enqueue and defer Speak_AI when speech streamer is busy");
		Speak_AI();
		Speak_AI();
		TEST_CHECK(voxDeferred.State == 1 && ListFirstItem(&Vox_SpeechQueuesByPriority[1]) != nullptr,
			"Speak_AI must not dequeue or drop deferred speech while Vox_SpeechStreamer is locked");
		AudioStreamerUnlock(Vox_SpeechStreamer);
		Flush_Speech();
		TEST_CHECK(voxDeferred.State == 2, "Flush deferred speech");

		Speech_Enqueue(&voxCrit, 0, 3);
		Speak_AI();
		TEST_CHECK(voxMid.State == 2 && voxCrit.State == 2,
			"Speak_AI critical preemption must reset discarded Vox_PendingSpeech State=2");

		// Stress concurrent AudioStreamerCreate/Destroy while streamerThread polls streams.
		AudioChannel extraCh[6]{};
		for (auto & ec : extraCh) {
			ec.driver = &mockDrv;
			ec.frameTime = 250;
			ec.bufferTime = 1000;
			audioChannelMakeStandard(&ec);
			audioAddChannel(&mockDev, &ec);
		}
		std::vector<std::thread> streamWorkers;
		for (int w = 0; w < 4; ++w) {
			streamWorkers.emplace_back([&mockDev]() {
				for (int k = 0; k < 40; ++k) {
					AudioStreamer * s = AudioStreamerCreate(&mockDev, SECONDS(2));
					if (s) {
						AudioStreamerLock(s);
						AudioStreamerUnlock(s);
						AudioStreamerDestroy(s);
					}
				}
			});
		}
		for (auto & sw : streamWorkers) {
			sw.join();
		}

		AudioStreamerDestroy(Vox_SpeechStreamer);
		Vox_SpeechStreamer = nullptr;
		Aux_Stream_Shutdown();

		Debug_Quiet = savedQuiet;
		Vox_TauntStreamer = savedTaunt;
		Vox_SpeechStreamer = savedSpeech;
		AudioMainDevice = savedMain;
	}
	AudioStreamerDeinit();
	TEST_CHECK(_CrtCheckMemory(), "Heap valid after Vox/Aux_Stream tests");
	std::printf("  PASS\n");
	return true;
}

bool Test_StreamBuffer_Zero_And_GlobalLevels_Reset()
{
	std::printf("[TEST 19] 0-byte STM_SBuffer/recalcBuffering rejection & Audio_Close_Device levels reset...\n");

	TEST_CHECK(STM_SBufferCreate(0, 0) == nullptr && STM_SBufferCreate(-8, 0) == nullptr,
		"STM_SBufferCreate must reject <= 0 byte sizes");
	TEST_CHECK(STM_StreamCreateSBuffers(nullptr, 0, 0, 0) == 0, "STM_StreamCreateSBuffers must reject 0 count/size");

	STM_STREAM * stm = STM_StreamCreate();
	TEST_CHECK(stm != nullptr && STM_StreamTotalBytes(stm) == 0, "Create empty STM_STREAM");
	STM_ACCESS * inAcc = STM_StreamAcquireAccess(stm, 0);
	TEST_CHECK(inAcc != nullptr && STM_AccessGetBlock(inAcc) == 0 && STM_AccessAdvance(inAcc, 0) == 0,
		"Empty STM_STREAM advance must not divide by zero");
	STM_AccessRelease(inAcc);
	STM_StreamDestroy(stm);

	// Verify 0-data-byte WAV fails cleanly in AudioStreamerPlayWAV and closes its file handle.
	InitAudioTimer();
	TEST_CHECK(AudioStreamerInit() == 1, "AudioStreamerInit for 0-byte WAV test");
	{
		struct TempWav {
			char path[MAX_PATH]{};
			~TempWav() { if (*path) DeleteFileA(path); }
		} tempWav;
		TEST_CHECK(GetTempFileNameA(".", "zwv", 0, tempWav.path) != 0, "Create temp 0-byte WAV path");
		struct {
			char riff[4];
			uint32_t riffSize;
			char wave[4], fmt[4];
			uint32_t fmtSize;
			uint16_t tag, channels;
			uint32_t rate, bytesPerSecond;
			uint16_t blockAlign, bits;
			char data[4];
			uint32_t dataSize;
		} emptyHeader = {{'R','I','F','F'}, 36, {'W','A','V','E'}, {'f','m','t',' '}, 16,
			1, 1, 22050, 44100, 2, 16, {'d','a','t','a'}, 0};
		{
			RawFileClass out(tempWav.path);
			TEST_CHECK(out.Open(FileClass::WRITE) &&
				out.Write(&emptyHeader, sizeof(emptyHeader)) == static_cast<int>(sizeof(emptyHeader)),
				"Write 0-data WAV fixture");
			out.Close();
		}

		AudioChannelDriver mockDrv{};
		mockDrv.lock = mockDrv.unlock = mockDrv.start = mockDrv.stop = [](AudioChannel *) { return vNO_ERROR; };
		AudioDevice mockDev{};
		mockDev.driver = &mockDrv;
		mockDev.maxChannels = 4;
		ListInit(&mockDev.channelList);
		LockInit(&mockDev.channelAccess);
		AudioChannel ch{};
		ch.driver = &mockDrv;
		ch.frameTime = 0;
		ch.bufferTime = 0;
		audioChannelMakeStandard(&ch);
		audioAddChannel(&mockDev, &ch);

		AudioStreamer * streamer = AudioStreamerCreate(&mockDev, SECONDS(7));
		TEST_CHECK(streamer != nullptr, "Create streamer for 0-byte recalcBuffering test");
		TEST_CHECK(AudioStreamerPlayWAV(streamer, tempWav.path, 0) == 0,
			"AudioStreamerPlayWAV must reject 0-byte frame_size/data WAV");
		TEST_CHECK(DeleteFileA(tempWav.path) != FALSE,
			"Failed AudioStreamerPlayWAV must close and release its opened file");
		tempWav.path[0] = '\0';
		AudioStreamerDestroy(streamer);
	}
	AudioStreamerDeinit();

	// Verify Audio_Close_Device restores Audio_Global_Levels to &AudioMasterData before freeing device.
	{
		AudioDevice * savedMain = AudioMainDevice;
		AudioAttribs * savedGlobal = Audio_Global_Levels;
		AudioAttribs savedMaster = AudioMasterData;

		AudioSystemMaster mockMaster{};
		mockMaster.close = [](AudioDevice *) {};
		AudioSystem mockSystem{};
		mockSystem.master = &mockMaster;
		LockInit(&mockSystem.lock);
		LockAcquire(&mockSystem.lock);

		auto * heapDev = static_cast<AudioDevice *>(operator new(sizeof(AudioDevice)));
		std::memset(heapDev, 0, sizeof(AudioDevice));
		ListNodeInit(&heapDev->nd);
		LockInit(&heapDev->lock);
		LockInit(&heapDev->channelAccess);
		ListInit(&heapDev->channelList);
		heapDev->system = &mockSystem;
		heapDev->systemUnit = 0;
		mockSystem.unit[0] = heapDev;
		AudioAttribsInit(&heapDev->Attribs);
		AudioLevelSet(&heapDev->Attribs.VolumeLevel, 0x2ACE);
		AudioLevelUpdate(&heapDev->Attribs.VolumeLevel);

		AudioMainDevice = heapDev;
		Audio_Global_Levels = &heapDev->Attribs;
		Audio_Close_Device();

		bool const restored = (AudioMainDevice == nullptr) &&
			(Audio_Global_Levels == &AudioMasterData) &&
			(AudioLevelGetVal(&Audio_Global_Levels->VolumeLevel) == 0x2ACE);

		AudioMasterData = savedMaster;
		Audio_Global_Levels = savedGlobal;
		AudioMainDevice = savedMain;

		TEST_CHECK(restored, "Audio_Close_Device failed to rebind Audio_Global_Levels to &AudioMasterData");
	}

	TEST_CHECK(_CrtCheckMemory(), "Heap valid after stream buffer and close-device tests");
	std::printf("  PASS\n");
	return true;
}

bool Test_Combat_Salvo_Burst_And_Cache_Lookup()
{
	std::printf("[TEST 20] 600-event combat salvo (Limit=5), O(1) cache lookup & format channel reuse...\n");

	struct TempBag {
		char name[MAX_PATH]{};
		~TempBag() { if (*name) DeleteFileA(name); }
	} bagPath;
	TEST_CHECK(GetTempFileNameA(".", "sal", 0, bagPath.name) != 0, "Create temp combat bag");

	constexpr int kNumSamples = 260;
	constexpr int kSampleBytes = 64;
	std::vector<unsigned char> bagBytes(kNumSamples * kSampleBytes, 0);
	{
		CCFileClass writer(bagPath.name);
		TEST_CHECK(writer.Open(FileClass::WRITE) &&
			writer.Write(bagBytes.data(), static_cast<int>(bagBytes.size())) == static_cast<int>(bagBytes.size()),
			"Write 260-sample bag fixture");
		writer.Close();
	}
	CCFileClass bagFile(bagPath.name);
	TEST_CHECK(bagFile.Open(FileClass::READ), "Open 260-sample bag fixture");

	std::vector<AudioIDXEntry> entries(kNumSamples);
	for (int i = 0; i < kNumSamples; ++i) {
		std::memset(&entries[i], 0, sizeof(AudioIDXEntry));
		std::snprintf(entries[i].Name, sizeof(entries[i].Name), "sfx_%03d", i);
		entries[i].Offset = i * kSampleBytes;
		entries[i].Size = kSampleBytes;
		entries[i].SampleRate = (i & 1) ? 11025u : 22050u;
		entries[i].Flags = (i & 1) ? 4u : 5u;
		entries[i].ChunkSize = 0;
	}
	std::sort(entries.begin(), entries.end(), [](AudioIDXEntry const & a, AudioIDXEntry const & b) {
		return _strnicmp(a.Name, b.Name, sizeof(AudioIDXEntry::Name)) < 0;
	});

	AudioIDXData idx{};
	idx.Samples = entries.data();
	idx.SampleCount = kNumSamples;
	idx.BagFile = &bagFile;

	// Verify 8 MB / 512-item AudioCache O(1) lookup and invalidation across 260 distinct IDs.
	{
		AudioCache * cache = AudioCacheCreate(&idx, 0x800000, 512, 0x2000);
		TEST_CHECK(cache != nullptr, "Create 8 MB / 512-item AudioCache");
		for (int i = 0; i < kNumSamples; ++i) {
			AudioCacheItem * item = AudioCacheLoadItem(cache, i);
			TEST_CHECK(item != nullptr && AudioCacheGetItem(cache, i) == item, "O(1) AudioCacheGetItem hit");
		}
		AudioCacheInvalidate(cache);
		TEST_CHECK(AudioCacheGetItem(cache, 0) == nullptr && AudioCacheGetItem(cache, kNumSamples - 1) == nullptr,
			"AudioCacheInvalidate must clear O(1) lookup index");
		AudioCacheDestroy(cache);
	}

	// Verify format-matching idle channel selection prefers live buffer with matching format.
	{
		AudioDevice dev{};
		dev.driver = AudioSystemDSD->driver;
		dev.DefaultFormat.Channels = 2;
		dev.DefaultFormat.SampleWidth = 2;
		dev.DefaultFormat.Rate = 22050;
		ListInit(&dev.channelList);
		LockInit(&dev.channelAccess);
		AudioChannel * chStereo = audioChannelCreate(&dev);
		AudioChannel * chMono11 = audioChannelCreate(&dev);
		TEST_CHECK(chStereo && chMono11, "Create channels for format-matching preference test");
		audioAddChannel(&dev, chStereo);
		audioAddChannel(&dev, chMono11);

		MockDirectSoundBuffer bufA, bufB;
		RA2_BindChannelTestBuffer(chStereo, &bufA);
		RA2_BindChannelTestBuffer(chMono11, &bufB);
		chMono11->current_format.Channels = 1;
		chMono11->current_format.SampleWidth = 2;
		chMono11->current_format.Rate = 11025;

		AudioFormat wantMono11{};
		wantMono11.Channels = 1;
		wantMono11.SampleWidth = 2;
		wantMono11.Rate = 11025;
		TEST_CHECK(AudioDeviceGetChannelForFormat(&dev, AUDIO_CHANNEL_TYPE_STD, &wantMono11) == chMono11,
			"AudioDeviceGetChannelForFormat must prefer matching idle channel over first channel");

		RA2_BindChannelTestBuffer(chStereo, nullptr);
		RA2_BindChannelTestBuffer(chMono11, nullptr);
		audioRemoveChannel(chStereo);
		audioRemoveChannel(chMono11);
		audioChannelDestroy(chStereo);
		audioChannelDestroy(chMono11);
	}

	// 600-event combat salvo burst (Limit=5): verify bounded pool, non-starvation of second class, and clean drain.
	AudioChannelDriver mockDrv{};
	mockDrv.start = mockDrv.lock = mockDrv.unlock = [](AudioChannel *) { return vNO_ERROR; };
	mockDrv.stop = [](AudioChannel * c) { c->Control.Status &= ~mAUDIO_CTRL_PLAYING; return vNO_ERROR; };
	AudioDevice dev{};
	dev.driver = &mockDrv;
	ListInit(&dev.channelList);
	LockInit(&dev.channelAccess);
	AudioAttribsInit(&dev.Attribs);
	AudioChannel channels[8]{};
	for (auto & ch : channels) {
		ch.driver = &mockDrv;
		audioChannelMakeStandard(&ch);
		audioAddChannel(&dev, &ch);
	}

	InitAudioTimer();
	TEST_CHECK(AudioEventSetUp(&dev, &idx) != 0, "AudioEventSetUp for 600-event salvo");
	struct EventCleanup { ~EventCleanup() { AudioEventCloseDown(); } } cleanup;

	AudioEventClass * cannon = Audio_Event_Type_Find("SalvoCannon");
	AudioEventClass * explosion = Audio_Event_Type_Find("SalvoExplosion");
	TEST_CHECK(cannon && explosion &&
		cannon->Audio_Event_Type_Add_Sample("sfx_000") &&
		explosion->Audio_Event_Type_Add_Sample("sfx_001"),
		"Register salvo SFX classes");
	cannon->Audio_Event_Type_Set_Limit(5);
	explosion->Audio_Event_Type_Set_Limit(5);

	// Leave one unflushed dead event in the pool to verify deadEventsCount > 0 never bypasses hot-pool Limit.
	AudioEventClass * scratchClass = Audio_Event_Type_Find("SalvoDeadDummy");
	TEST_CHECK(scratchClass && scratchClass->Audio_Event_Type_Add_Sample("sfx_002"), "Register dead dummy SFX class");
	AudioEvent * deadDummy = AudioEventCreate(scratchClass);
	TEST_CHECK(deadDummy != nullptr, "Create dummy event before salvo");
	AudioEventKill(deadDummy);

	int cannonQueued = 0;
	for (int i = 0; i < 600; ++i) {
		if (AudioEventCreate(cannon)) {
			++cannonQueued;
		}
	}
	TEST_CHECK(cannonQueued == AUDIO_MAX_EVENTS / 2 && AudioEventsCount == (AUDIO_MAX_EVENTS / 2) + 1,
		"600-event single-class salvo must cap at hot-pool threshold even when deadEventsCount > 0");

	int explosionQueued = 0;
	for (int i = 0; i < 20; ++i) {
		if (AudioEventCreate(explosion)) {
			++explosionQueued;
		}
	}
	TEST_CHECK(explosionQueued == 5,
		"Second SFX class (Limit=5) must still acquire its full Limit during a 600-event salvo");

	AudioServiceAllEvents();
	TEST_CHECK(AudioEventsCount <= 10, "AudioServiceAllEvents must enforce Limit=5 per class");
	AudioKillAllEvents();
	TEST_CHECK(AudioEventsCount == 0 && cannon->SamplesOK == 1 && explosion->SamplesOK == 1 && _CrtCheckMemory(),
		"Salvo events drained cleanly with SamplesOK intact and heap valid");

	// Verify PlayIndexAtPos handles null Voc_StaticSoundNodes and ThemeControl strips $/#:
	TEST_CHECK(VocClass::PlayIndexAtPos(0, Coord(0, 0, 0), 0) == nullptr,
		"PlayIndexAtPos with null Voc_StaticSoundNodes must return nullptr cleanly");
	{
		char const * themeIniText = "[TestTheme]\nSound=$#hellmarch\nNormal=yes\n";
		RAMFileClass themeIniFile(const_cast<char *>(themeIniText), static_cast<int>(std::strlen(themeIniText)));
		CCINIClass themeIni;
		TEST_CHECK(themeIni.Load(themeIniFile, false) != 0, "Load ThemeControl INI fixture");
		ThemeControl ctrl;
		std::strcpy(ctrl.Name, "TestTheme");
		TEST_CHECK(ctrl.Fill_In(themeIni) && std::strcmp(ctrl.Sound, "hellmarch") == 0,
			"ThemeControl::Fill_In must strip leading $/#: cleanly via memmove");
	}

	std::printf("  PASS\n");
	return true;
}
#endif

}

int main(void)
{
	bool ok = true;
	ok = Test_Blowfish_Builtin() && ok;
	ok = Test_AudLock_And_Channel_Safety() && ok;
	ok = Test_Timers_Monotonic_And_No_Tick0_Wrap() && ok;
	ok = Test_Bink_Missing_Graceful_Skip() && ok;
	ok = Test_CopyProtection_And_FPU() && ok;
	ok = Test_LAA_HighBit_Pointer_Safety() && ok;
	ok = Test_Audio_Streamer_Lifecycle() && ok;
	ok = Test_Com_Map_Identity_And_Lifetime() && ok;
#ifdef RA2_MODERN_BUILD
	ok = Test_Speech_Queue_Allocation() && ok;
	ok = Test_Combat_Audio() && ok;
	ok = Test_Wave_Formats() && ok;
	ok = Test_DirectSound_Channels() && ok;
	ok = _CrtCheckMemory() && ok;
	ok = Test_Packed_Wide_Strings() && ok;
#ifdef _WIN64
	ok = Test_Native64_Pointers() && ok;
	ok = Test_Native64_Object_Stream() && ok;
#endif
	ok = Test_Sidebar_Rows() && ok;
	ok = Test_Save_Compression() && ok;
	ok = Test_Campaign_Save() && ok;
	ok = Test_Named_Save_Metadata() && ok;
	ok = Test_Audio_Random_Isolation() && ok;
	ok = Test_VQA_Audio_X64_And_Timer_Sync() && ok;
	ok = Test_AudioLevel_Concurrency_And_Update_Clamp() && ok;
	ok = Test_Vox_Bounds_Pending_And_AuxStream() && ok;
	ok = Test_StreamBuffer_Zero_And_GlobalLevels_Reset() && ok;
	ok = Test_Combat_Salvo_Burst_And_Cache_Lookup() && ok;
	ok = _CrtCheckMemory() && ok;
#endif

	if (!ok) {
		std::fprintf(stderr, "\nWIN RUNTIME TEST SUITE FAILED.\n");
		return 1;
	}
	std::printf("\nALL WIN RUNTIME TESTS PASSED.\n");
	return 0;
}
