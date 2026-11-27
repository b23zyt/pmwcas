// Copyright (c) Microsoft Corporation. All rights reserved.
// Licensed under the MIT license.

#pragma once

#include <unistd.h>

#ifdef WIN32
#include <intrin.h>
#endif

#ifdef PMDK
#include <libpmemobj.h>
#endif

#include "include/environment.h"

namespace pmwcas {

struct NVRAM {
#ifdef PMEM
  /// How many cycles to delay for an emulated NVRAM write
  static uint64_t write_delay_cycles;
  static double write_byte_per_cycle;
  static bool use_clflush;

  static void InitializeClflush() {
    use_clflush = true;
    LOG(INFO) << "Will use CLFLUSH";
  }

  static void InitializeSpin(uint64_t delay_ns, bool emulate_wb) {
    use_clflush = false;
    if(delay_ns) {
      uint64_t start = __rdtsc();

#ifdef WIN32
      Sleep(1000);  // 1 second
#else
      sleep(1);
#endif

      uint64_t end = __rdtsc();
      write_delay_cycles = (double)(end - start) / 1000000000 * delay_ns;
    }
    LOG(INFO) << "Write delay: " << delay_ns << "ns (" <<
        write_delay_cycles << " cycles)";

    if(emulate_wb) {
      char test_array[kCacheLineSize];
      unsigned int not_used = 0;
      uint64_t start = __rdtscp(&not_used);
      _mm_clflush(test_array);
      uint64_t end = __rdtscp(&not_used);
      write_byte_per_cycle = (double)kCacheLineSize / (end - start);
    } else {
      write_byte_per_cycle = 0;
    }

    LOG(INFO) << "BW emulation: " << write_byte_per_cycle << " bytes per cycle";
  }

  /// [private-word extension] Write back the cache lines of [data, data+bytes)
  /// without waiting for completion (CLWB-like). Must be followed by Drain()
  /// before the data may be assumed durable. With PMDK we only have the
  /// combined persist call, so this falls back to Flush() and Drain() is a
  /// no-op: correct, but one drain per call instead of one per batch.
  static inline void FlushNoDrain(uint64_t bytes, const void* data) {
#ifdef PMDK
    Flush(bytes, data);
#else
    if(use_clflush) {
      RAW_CHECK(data, "null data");
      // uint64_t ncachelines = (bytes + kCacheLineSize - 1) / kCacheLineSize;
      // // Flush each cacheline in the given [data, data + bytes) range
      // for(uint64_t i = 0; i < ncachelines; ++i) {
      //   _mm_clflush(&((char*)data)[i * ncachelines]);
      // }
      // was a bug: should flash kCacheLineSize every time, not ncachelines, also it doesn't gaurantee each flush is on a single cache
      uintptr_t start = (uintptr_t)data & ~(uintptr_t)(kCacheLineSize - 1);
+     for(uintptr_t a = start; a < (uintptr_t)data + bytes; a += kCacheLineSize) {
+       _mm_clflush((const void*)a);
      }
    }
#endif
  }

  /// [private-word extension] Wait for all FlushNoDrain() calls (SFENCE).
  static inline void Drain() {
#ifndef PMDK
    if(use_clflush) {
      _mm_sfence();
    }
#endif
  }

  static inline void Flush(uint64_t bytes, const void* data) {
#ifdef PMDK
    auto pmdk_allocator = reinterpret_cast<PMDKAllocator*>(Allocator::Get());
    pmdk_allocator->PersistPtr(data, bytes);
#else
    if(use_clflush) {
      RAW_CHECK(data, "null data");
      // FIX (pre-existing bug): the stride used to be i * ncachelines instead of
      // i * kCacheLineSize, so ranges larger than one line (e.g. the whole
      // descriptor) flushed the first line several times and skipped the rest.
      uintptr_t start = (uintptr_t)data & ~(uintptr_t)(kCacheLineSize - 1);
      for(uintptr_t a = start; a < (uintptr_t)data + bytes; a += kCacheLineSize) {
        _mm_clflush((const void*)a);
      }
    } else {
#if 0
      // Previously this was calculated outside the [if] block, slowing down
      // read-only workloads (slower than with clflush).
      //
      // Update #2: perhaps the fairest way is comment out this whole else
      // block so it does nothing when we don't specify delays.
      if(write_delay_cycles > 0) {
        unsigned int aux = 0;
        uint64_t bw_cycles = write_byte_per_cycle > 0 ?
          bytes / write_byte_per_cycle : 0;
        uint64_t start = __rdtscp(&aux);

        while (__rdtscp(&aux) - start < write_delay_cycles + bw_cycles) {
          // SPIN
        }
      }
#endif
    }
#endif  // PMDK
  }
#endif  // PMEM
};

}  // namespace pmwcas
