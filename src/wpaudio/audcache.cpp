// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).
#include "always.h"
#include "audcache.h"
#include <string.h>
#ifdef RA2_MODERN_BUILD
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace {

constexpr uint64_t kAudioCacheIndexMagic = 0x5241324143484958ULL;

struct AudioCacheIndex
{
	std::vector<AudioCacheItem *> direct;
	std::unordered_map<int, AudioCacheItem *> overflow;

	explicit AudioCacheIndex(AudioIDXData * bag)
	{
		if (bag && bag->SampleCount > 0 && bag->SampleCount <= 65536) {
			direct.resize(static_cast<size_t>(bag->SampleCount), nullptr);
		}
		overflow.reserve(64);
	}

	AudioCacheItem * Get(int id) const
	{
		if (id >= 0 && static_cast<size_t>(id) < direct.size()) {
			return direct[static_cast<size_t>(id)];
		}
		auto it = overflow.find(id);
		return it != overflow.end() ? it->second : nullptr;
	}

	void Set(int id, AudioCacheItem * item)
	{
		if (id >= 0 && static_cast<size_t>(id) < direct.size()) {
			direct[static_cast<size_t>(id)] = item;
			return;
		}
		overflow[id] = item;
	}

	void Remove(int id, AudioCacheItem * item)
	{
		if (id >= 0 && static_cast<size_t>(id) < direct.size()) {
			if (direct[static_cast<size_t>(id)] == item) {
				direct[static_cast<size_t>(id)] = nullptr;
			}
			return;
		}
		auto it = overflow.find(id);
		if (it != overflow.end() && it->second == item) {
			overflow.erase(it);
		}
	}

	void Clear()
	{
		std::fill(direct.begin(), direct.end(), nullptr);
		overflow.clear();
	}
};

struct AudioCacheIndexSlot
{
	uint64_t magic;
	AudioCacheIndex * index;
};

static_assert(sizeof(AudioCacheIndexSlot) <= sizeof(AudioCache::Reserved));

AudioCacheIndex * GetCacheIndex(AudioCache * cache)
{
	if (!cache) {
		return nullptr;
	}
	AudioCacheIndexSlot slot{};
	memcpy(&slot, cache->Reserved, sizeof(slot));
	return slot.magic == kAudioCacheIndexMagic ? slot.index : nullptr;
}

void SetCacheIndex(AudioCache * cache, AudioCacheIndex * index)
{
	AudioCacheIndexSlot slot{};
	if (index) {
		slot.magic = kAudioCacheIndexMagic;
		slot.index = index;
	}
	memcpy(cache->Reserved, &slot, sizeof(slot));
}

}
#endif

// FUNCTION: GAMEMD 0x004019E0
AudioCache * __fastcall AudioCacheCreate(AudioIDXData * bag, int cacheSize, int maxItems, int frameSize)
{
	AudioCache * cache;
	int frameBytes;
	int pages;

	cache = new AudioCache;
	memset(cache, 0, sizeof(AudioCache));

	cache->bag = bag;
	cache->frameSize = frameSize;
	frameBytes = sizeof(AudioFrame) + frameSize;
	pages = cacheSize / frameBytes;
	cache->framePool = MemoryPoolCreate(pages, frameBytes);
	cache->itemPool = MemoryPoolCreate(maxItems, sizeof(AudioCacheItem));
	ListInit(&cache->items);
#ifdef RA2_MODERN_BUILD
	SetCacheIndex(cache, new AudioCacheIndex(bag));
#endif

	if (!cache->framePool || !cache->itemPool) {
		AudioCacheDestroy(cache);
		cache = 0;
	}
	return cache;
}

// FUNCTION: GAMEMD 0x00401B00
void __fastcall AudioCacheDestroy(AudioCache * cache)
{
	AudioCacheItem * item;

	while ((item = (AudioCacheItem *)ListNodeNext(&cache->items))) {
		AudioCacheItemFree(item);
	}
	if (cache->framePool) {
		MemoryPoolDestroy(cache->framePool);
	}
	if (cache->itemPool) {
		MemoryPoolDestroy(cache->itemPool);
	}
#ifdef RA2_MODERN_BUILD
	if (AudioCacheIndex * index = GetCacheIndex(cache)) {
		delete index;
		SetCacheIndex(cache, nullptr);
	}
#endif
	delete cache;
}

// FUNCTION: GAMEMD 0x00401BB0
AudioCacheItem * __fastcall AudioCacheGetItem(AudioCache * cache, int id)
{
#ifdef RA2_MODERN_BUILD
	if (!cache) {
		return nullptr;
	}
	if (AudioCacheIndex * index = GetCacheIndex(cache)) {
		AudioCacheItem * item = index->Get(id);
		if (item && item->id == id && item->valid) {
			return item;
		}
		return nullptr;
	}
#endif
	AudioCacheItem * item;
	AudioCacheItem * head;

	item = head = (AudioCacheItem *)&cache->items;
	while ((item = (AudioCacheItem *)item->nd.next) != head) {
		if (item->id == id && item->valid) {
			return item;
		}
	}
	return 0;
}

// FUNCTION: GAMEMD 0x00401BE0
void __fastcall AudioCacheInvalidate(AudioCache * cache)
{
	AudioCacheItem * item;
	AudioCacheItem * head;

#ifdef RA2_MODERN_BUILD
	if (!cache) {
		return;
	}
	if (AudioCacheIndex * index = GetCacheIndex(cache)) {
		index->Clear();
	}
#endif
	item = head = (AudioCacheItem *)&cache->items;
	while ((item = (AudioCacheItem *)item->nd.next) != head) {
		item->valid = 0;
	}
}

// FUNCTION: GAMEMD 0x00401C00
AudioCacheItem * __fastcall AudioCacheLoadItem(AudioCache * cache, int id)
{
	AudioCacheItem * item;
	int error;

	if ((item = AudioCacheGetItem(cache, id))) {
		ListNodeRemove(&item->nd);
		ListNodeAppend(&cache->items, &item->nd);
		return item;
	}

	if (cache->bag->OpenSample(id)) {
		item = (AudioCacheItem *)MemoryPoolGetItem(cache->itemPool);
		if (!item) {
			AudioCacheFreeOldestItem(cache);
			item = (AudioCacheItem *)MemoryPoolGetItem(cache->itemPool);
			if (!item) {
				cache->bag->ClearCurrentSample();
				return 0;
			}
		}

		item->id = id;
		item->cache = cache;
		ListNodeInit(&item->nd);
		LockInit(&item->lock);
		AudioSampleInit(&item->sample);
		AudioFormatInit(&item->format);
		item->sample.Format = &item->format;

		error = 0;
		{
			int bytesToTransfer;
			int bytes;
			int bytesTransfered;

			bytesToTransfer = cache->bag->CurrentSampleSize;
			while (bytesToTransfer) {
				AudioFrame * frame;
				void * data;

				if ((bytes = cache->frameSize) > bytesToTransfer) {
					bytes = bytesToTransfer;
				}

				while (!(frame = (AudioFrame *)MemoryPoolGetItem(cache->framePool))) {
					if (!AudioCacheFreeOldestItem(cache)) {
						break;
					}
				}
				if (!frame) {
					error = 1;
					break;
				}

#ifdef RA2_MODERN_BUILD
				data = static_cast<void *>(frame + 1);
#else
				data = (void *)((unsigned)frame + sizeof(AudioFrame));
#endif
				AudioFrameInit(frame, data, bytes);
				AudioSampleAddFrame(&item->sample, frame);
				bytesTransfered = cache->bag->ReadSample(data, bytes);
				if (bytesTransfered != bytes) {
					error = 1;
					break;
				}
				bytesToTransfer -= bytesTransfered;
			}
		}

		if (!error) {
			cache->bag->GetSampleInformation(item->id, &item->format);
			ListNodeAppend(&cache->items, &item->nd);
			item->valid = 1;
#ifdef RA2_MODERN_BUILD
			if (AudioCacheIndex * index = GetCacheIndex(cache)) {
				index->Set(item->id, item);
			}
#endif
			cache->bag->ClearCurrentSample();
			return item;
		}
#ifdef RA2_MODERN_BUILD
		cache->bag->ClearCurrentSample();
#endif
		AudioCacheItemFree(item);
	}
	return 0;
}

// FUNCTION: GAMEMD 0x00401EF0
int __fastcall AudioCacheFreeOldestItem(AudioCache * cache)
{
	AudioCacheItem * item;

	item = (AudioCacheItem *)ListNodePrev(&cache->items);
	while (item) {
		if (!AudioCacheItemInUse(item)) {
			AudioCacheItemFree(item);
			return 1;
		}
		item = (AudioCacheItem *)ListNodePrev((ListNode *)item);
	}
	return 0;
}

// FUNCTION: GAMEMD 0x00401F80
void __fastcall AudioCacheItemLock(AudioCacheItem * item)
{
	LockAcquire(&item->lock);
}

// FUNCTION: GAMEMD 0x00401F90
void __fastcall AudioCacheItemUnlock(AudioCacheItem * item)
{
	LockRelease(&item->lock);
}

// FUNCTION: GAMEMD 0x00401FB0
int __fastcall AudioCacheItemInUse(AudioCacheItem * item)
{
	return item->lock.count;
}

// FUNCTION: GAMEMD 0x00401FC0
void __fastcall AudioCacheItemFree(AudioCacheItem * item)
{
#ifdef RA2_MODERN_BUILD
	if (item && item->cache) {
		if (AudioCacheIndex * index = GetCacheIndex(item->cache)) {
			index->Remove(item->id, item);
		}
	}
#endif
	if (ListNodeInList(&item->nd)) {
		ListNodeRemove(&item->nd);
	}

	{
		AudioFrame * frame;

		while ((frame = (AudioFrame *)ListNodeNext(&item->sample.Frames))) {
			ListNodeRemove(&frame->nd);
			AudioFrameDeinit(frame);
			MemoryPoolReturnItem(item->cache->framePool, frame);
		}
	}

	AudioSampleDeinit(&item->sample);
	MemoryPoolReturnItem(item->cache->itemPool, item);
}

// FUNCTION: GAMEMD 0x00402020
int __fastcall AudioCacheItemId(AudioCacheItem * item)
{
	return item->id;
}

// FUNCTION: GAMEMD 0x00402030
AudioSample * __fastcall AudioCacheItemSample(AudioCacheItem * item)
{
	return &item->sample;
}
