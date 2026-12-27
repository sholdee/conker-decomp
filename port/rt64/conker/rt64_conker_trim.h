// Texture packs for Conker in RT64 play (internal to the renderer). MIT license: see port/rt64/LICENSE.rt64.
#pragma once

#include "render/rt64_texture_cache.h"
#include <chrono>
#include <mutex>
#include <thread>

namespace RT64::Conker {
    // Frees the pictures of the pack that the game does not use now, down to the limit of setReplacementPoolMaxSize. RT64
    // itself does so only when it loads the next picture, and deletes them with a later picture of the game. That is too
    // late after a change in the menu: the larger targets come first. The upload thread can hold such a picture while it
    // works on a batch, so this waits for the end of the batch, at most 100 ms. After that, RT64 frees them later.
    inline void trimPack(TextureCache &cache) {
        for (const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);;) {
            {
                std::scoped_lock lock(cache.textureMapMutex, cache.uploadQueueMutex);
                if (!cache.conkerUploading) {
                    cache.textureMap.replacementMap.evict(cache.textureMap.evictedTextures);
                    break;
                }
            }
            if (std::chrono::steady_clock::now() >= end) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        // RT64's own way to delete them: now, or when the last workload that can still draw them is done.
        cache.incrementLock();
        cache.decrementLock();
    }
}
