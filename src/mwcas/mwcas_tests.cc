// Copyright (c) Microsoft Corporation. All rights reserved.
// Licensed under the MIT license.

#include <gtest/gtest.h>
#include <stdlib.h>
#include <atomic>
#include <unistd.h>
#include <string>
#include <thread>
#include <vector>
#include "common/allocator_internal.h"
#include "include/pmwcas.h"
#include "include/environment.h"
#include "include/allocator.h"
#include "include/status.h"
#include "util/random_number_generator.h"
#include "util/auto_ptr.h"
#include "mwcas/mwcas.h"
#ifdef WIN32
#include "environment/environment_windows.h"
#else
#include "environment/environment_linux.h"
#endif

namespace pmwcas {

typedef pmwcas::MwcTargetField<uint64_t> PMwCASPtr;

const uint32_t kDescriptorPoolSize = 0x400;
const uint32_t kTestArraySize = 0x80;
const uint32_t kWordsToUpdate = 4;
const std::string kSharedMemorySegmentName = "mwcastest";

GTEST_TEST(PMwCASTest, SingleThreadedUpdateSuccess) {
  auto thread_count = Environment::Get()->GetCoreCount();
  std::unique_ptr<pmwcas::DescriptorPool> pool(
    new pmwcas::DescriptorPool(kDescriptorPoolSize, thread_count));
  RandomNumberGenerator rng(rand(), 0, kTestArraySize);
  PMwCASPtr test_array[kTestArraySize];
  PMwCASPtr* addresses[kWordsToUpdate];
  uint64_t values[kWordsToUpdate];

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    test_array[i] = 0;
    addresses[i] = nullptr;
    values[i] = 0;
  }

  pool.get()->GetEpoch()->Protect();

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    retry:
    uint64_t idx = rng.Generate();
    for (uint32_t existing_entry = 0; existing_entry < i; ++existing_entry) {
      if (addresses[existing_entry] == reinterpret_cast<PMwCASPtr*>(
          &test_array[idx])) {
        goto retry;
      }
    }

    addresses[i] = reinterpret_cast<PMwCASPtr*>(&test_array[idx]);
    values[i] = test_array[idx].GetValueProtected();
  }

  Descriptor* descriptor = pool->AllocateDescriptor();
  EXPECT_NE(nullptr, descriptor);

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    descriptor->AddEntry((uint64_t*)addresses[i], values[i], 1ull);
  }

  EXPECT_TRUE(descriptor->MwCAS());

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    EXPECT_EQ(1ull, *((uint64_t*)addresses[i]));
  }

  pool.get()->GetEpoch()->Unprotect();
  Thread::ClearRegistry(true);
}

GTEST_TEST(PMwCASTest, SingleThreadedAbort) {
  auto thread_count = Environment::Get()->GetCoreCount();
  std::unique_ptr<pmwcas::DescriptorPool> pool(
    new pmwcas::DescriptorPool(kDescriptorPoolSize, thread_count));
  RandomNumberGenerator rng(rand(), 0, kTestArraySize);
  PMwCASPtr test_array[kTestArraySize];
  PMwCASPtr* addresses[kWordsToUpdate];

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    test_array[i] = 0;
    addresses[i] = nullptr;
  }

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    retry:
    uint64_t idx = rng.Generate();
    for (uint32_t existing_entry = 0; existing_entry < i; ++existing_entry) {
      if (addresses[existing_entry] == reinterpret_cast<PMwCASPtr*>(
          &test_array[idx])) {
        goto retry;
      }
    }

    addresses[i] = reinterpret_cast<PMwCASPtr*>(&test_array[idx]);
  }

  pool.get()->GetEpoch()->Protect();

  Descriptor* descriptor = pool->AllocateDescriptor();
  EXPECT_NE(nullptr, descriptor);

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    descriptor->AddEntry((uint64_t*)addresses[i], 0ull, 1ull);
  }

  EXPECT_TRUE(descriptor->Abort().ok());

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    EXPECT_EQ(0ull, *((uint64_t*)addresses[i]));
  }

  pool.get()->GetEpoch()->Unprotect();
  Thread::ClearRegistry(true);
}

GTEST_TEST(PMwCASTest, SingleThreadedConflict) {
  auto thread_count = Environment::Get()->GetCoreCount();
  std::unique_ptr<pmwcas::DescriptorPool> pool(
    new pmwcas::DescriptorPool(kDescriptorPoolSize, thread_count));
  RandomNumberGenerator rng(rand(), 0, kTestArraySize);
  PMwCASPtr test_array[kTestArraySize];
  PMwCASPtr* addresses[kWordsToUpdate];

  for (uint32_t i = 0; i < kTestArraySize; ++i) {
    test_array[i] = 0ull;
  }

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    addresses[i] = nullptr;
  }

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    retry:
    uint64_t idx = rng.Generate();
    for (uint32_t existing_entry = 0; existing_entry < i; ++existing_entry) {
      if (addresses[existing_entry] == reinterpret_cast<PMwCASPtr*>(
          &test_array[idx])) {
        goto retry;
      }
    }

    addresses[i] = reinterpret_cast<PMwCASPtr*>(&test_array[idx]);
  }

  pool.get()->GetEpoch()->Protect();

  Descriptor* descriptor = pool->AllocateDescriptor();
  EXPECT_NE(nullptr, descriptor);

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    descriptor->AddEntry((uint64_t*)addresses[i], 0ull, 1ull);
  }

  EXPECT_TRUE(descriptor->MwCAS());

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    EXPECT_EQ(1ull, *((uint64_t*)addresses[i]));
  }

  pool.get()->GetEpoch()->Unprotect();

  pool.get()->GetEpoch()->Protect();

  descriptor = pool->AllocateDescriptor();
  EXPECT_NE(nullptr, descriptor);

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    descriptor->AddEntry((uint64_t*)addresses[i], 0ull, 1ull);
  }

  EXPECT_FALSE(descriptor->MwCAS());

  pool.get()->GetEpoch()->Unprotect();
  Thread::ClearRegistry(true);
}

#ifdef PMEM
GTEST_TEST(PMwCASTest, SingleThreadedRecovery) {
  auto thread_count = Environment::Get()->GetCoreCount();
  RandomNumberGenerator rng(rand(), 0, kTestArraySize);
  PMwCASPtr* addresses[kWordsToUpdate];
  PMwCASPtr* test_array = nullptr;

  // Round shared segment (descriptor pool and test data) up to cacheline size
  uint64_t segment_size = sizeof(DescriptorPool) +
    sizeof(DescriptorPool::Metadata) +
    sizeof(Descriptor) * kDescriptorPoolSize +
    sizeof(PMwCASPtr) * kTestArraySize;

  // Create a shared memory segment. This will serve as our test area for
  // the first PMwCAS process that "fails" and will be re-attached to a new
  // descriptor pool and recovered.
  unique_ptr_t<char> memory_segment = alloc_unique<char>(segment_size);
  ::memset(memory_segment.get(), 0, segment_size);
  void* segment_raw = memory_segment.get();

  // Record descriptor count and the initial virtual address of the shm space
  // for recovery later
  DescriptorPool::Metadata *metadata = (DescriptorPool::Metadata*)segment_raw;
  metadata->descriptor_count = kDescriptorPoolSize;
  metadata->initial_address = (uintptr_t)segment_raw;

  DescriptorPool *pool = (DescriptorPool*)((char*)segment_raw + sizeof(DescriptorPool::Metadata));

  test_array = (PMwCASPtr*)((uintptr_t)segment_raw + sizeof(DescriptorPool) +
    sizeof(DescriptorPool::Metadata) +
    sizeof(Descriptor) * kDescriptorPoolSize);

  // Create a new descriptor pool using an existing memory block, which will
  // be reused by new descriptor pools that will recover from whatever is in the
  // pool from previous runs.
  new (pool) DescriptorPool(kDescriptorPoolSize, thread_count, false);

  for (uint32_t i = 0; i < kTestArraySize; ++i) {
    test_array[i] = 0ull;
  }

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    addresses[i] = nullptr;
  }

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
  retry:
    uint64_t idx = rng.Generate();
    for (uint32_t existing_entry = 0; existing_entry < i; ++existing_entry) {
      if (addresses[existing_entry] == reinterpret_cast<PMwCASPtr*>(
          &test_array[idx])) {
        goto retry;
      }
    }
    addresses[i] = reinterpret_cast<PMwCASPtr*>(&test_array[idx]);
  }
  
  pool->GetEpoch()->Protect();

  Descriptor* descriptor = pool->AllocateDescriptor();
  EXPECT_NE(nullptr, descriptor);

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    descriptor->AddEntry((uint64_t*)addresses[i], 0ull, 1ull);
  }

  EXPECT_TRUE(descriptor->MwCAS());

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    EXPECT_EQ(1ull, *((uint64_t*)addresses[i]));
  }

  pool->GetEpoch()->Unprotect();
  Thread::ClearRegistry(true);

  // Create a fresh descriptor pool from the previous pools existing memory.
  pool->Recovery(false);

  // The prior MwCAS succeeded, so check whether the pool recovered correctly
  // by ensuring the updates are still present.
  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    EXPECT_EQ(1ull, *((uint64_t*)addresses[i]));
  }

  pool->GetEpoch()->Protect();

  descriptor = pool->AllocateDescriptor();
  EXPECT_NE(nullptr, descriptor);

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    descriptor->AddEntry((uint64_t*)addresses[i], 1ull, 2ull);
  }

  EXPECT_FALSE(descriptor->MwCASWithFailure());

  Thread::ClearRegistry(true);

  pool->Recovery(false);
  // Recovery should have rolled back the previously failed pmwcas.
  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    EXPECT_EQ(1ull, *((uint64_t*)addresses[i]));
  }

  pool->GetEpoch()->Protect();

  descriptor = pool->AllocateDescriptor();
  EXPECT_NE(nullptr, descriptor);

  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    descriptor->AddEntry((uint64_t*)addresses[i], 1ull, 2ull);
  }

  EXPECT_FALSE(descriptor->MwCASWithFailure(0, true));

  Thread::ClearRegistry(true);

  pool->Recovery(false);

  // Recovery should have rolled forward the previously failed pmwcas that made
  // it through the first phase (installing all descriptors).
  for (uint32_t i = 0; i < kWordsToUpdate; ++i) {
    EXPECT_EQ(2ull, *((uint64_t*)addresses[i]));
  }

  Thread::ClearRegistry(true);
}
#endif


// ---------------------------------------------------------------------------
// Private word tests (see Descriptor::AddPrivateEntry). A private word is
// written only by the thread that runs the MwCAS, after the MwCAS succeeded.
// ---------------------------------------------------------------------------

// Private words may use all 64 bits (including the 3 flag MSBs).
const uint64_t kPrivNew0 = 0xE000000000000042ull;
const uint64_t kPrivNew1 = 0xF000000000000003ull;

GTEST_TEST(PrivateWordTest, SingleThreadedSuccess) {
  auto thread_count = Environment::Get()->GetCoreCount();
  std::unique_ptr<pmwcas::DescriptorPool> pool(
    new pmwcas::DescriptorPool(kDescriptorPoolSize, thread_count));
  PMwCASPtr shared[2];
  uint64_t priv[2];
  shared[0] = 0ull;
  shared[1] = 0ull;
  priv[0] = 7ull;
  priv[1] = 8ull;

  pool->GetEpoch()->Protect();
  Descriptor* d = pool->AllocateDescriptor();
  ASSERT_NE(nullptr, d);
  d->AddEntry((uint64_t*)&shared[0], 0ull, 1ull);
  // The old value of a private word is never compared: 99 != 7 on purpose.
  d->AddPrivateEntry(&priv[0], 99ull, kPrivNew0);
  d->AddEntry((uint64_t*)&shared[1], 0ull, 2ull);
  d->AddPrivateEntry(&priv[1], 8ull, kPrivNew1);
  EXPECT_TRUE(d->MwCAS());

  EXPECT_EQ(1ull, (uint64_t)shared[0]);
  EXPECT_EQ(2ull, (uint64_t)shared[1]);
  EXPECT_EQ(kPrivNew0, priv[0]);
  EXPECT_EQ(kPrivNew1, priv[1]);

  pool->GetEpoch()->Unprotect();
  Thread::ClearRegistry(true);
}

GTEST_TEST(PrivateWordTest, FailureLeavesPrivateUntouched) {
  auto thread_count = Environment::Get()->GetCoreCount();
  std::unique_ptr<pmwcas::DescriptorPool> pool(
    new pmwcas::DescriptorPool(kDescriptorPoolSize, thread_count));
  PMwCASPtr shared[2];
  uint64_t priv[2];
  shared[0] = 0ull;
  shared[1] = 5ull;   // does not match the expected old value below
  priv[0] = 7ull;
  priv[1] = 8ull;

  pool->GetEpoch()->Protect();
  Descriptor* d = pool->AllocateDescriptor();
  ASSERT_NE(nullptr, d);
  d->AddEntry((uint64_t*)&shared[0], 0ull, 1ull);
  d->AddEntry((uint64_t*)&shared[1], 0ull, 2ull);
  d->AddPrivateEntry(&priv[0], 7ull, kPrivNew0);
  d->AddPrivateEntry(&priv[1], 8ull, kPrivNew1);
  EXPECT_FALSE(d->MwCAS());

  EXPECT_EQ(0ull, (uint64_t)shared[0]);
  EXPECT_EQ(5ull, (uint64_t)shared[1]);
  EXPECT_EQ(7ull, priv[0]);
  EXPECT_EQ(8ull, priv[1]);

  pool->GetEpoch()->Unprotect();
  Thread::ClearRegistry(true);
}

GTEST_TEST(PrivateWordTest, OnlyPrivateWords) {
  auto thread_count = Environment::Get()->GetCoreCount();
  std::unique_ptr<pmwcas::DescriptorPool> pool(
    new pmwcas::DescriptorPool(kDescriptorPoolSize, thread_count));
  uint64_t priv[2] = {1ull, 2ull};

  pool->GetEpoch()->Protect();
  Descriptor* d = pool->AllocateDescriptor();
  ASSERT_NE(nullptr, d);
  d->AddPrivateEntry(&priv[0], 1ull, 10ull);
  d->AddPrivateEntry(&priv[1], 2ull, 20ull);
  EXPECT_TRUE(d->MwCAS());
  EXPECT_EQ(10ull, priv[0]);
  EXPECT_EQ(20ull, priv[1]);

  // The descriptor is recycled and can be used again, with and without private
  // words (private_count_ must have been reset).
  d = pool->AllocateDescriptor();
  ASSERT_NE(nullptr, d);
  PMwCASPtr w;
  w = 0ull;
  d->AddEntry((uint64_t*)&w, 0ull, 3ull);
  EXPECT_TRUE(d->MwCAS());
  EXPECT_EQ(3ull, (uint64_t)w);

  pool->GetEpoch()->Unprotect();
  Thread::ClearRegistry(true);
}

// Several threads update two shared words together and one private word each.
// Invariants: both shared words equal the total number of successful MwCASes,
// and every private word equals its owner's number of successes (it is stored
// if and only if the MwCAS succeeded, exactly once).
GTEST_TEST(PrivateWordTest, MultiThreadedCounters) {
  const uint32_t kThreads = 4;
  const uint32_t kIterations = 20000;
  std::unique_ptr<pmwcas::DescriptorPool> pool(
    new pmwcas::DescriptorPool(kDescriptorPoolSize, kThreads));

  struct alignas(kCacheLineSize) Slot { uint64_t value; };
  PMwCASPtr shared[2];
  shared[0] = 0ull;
  shared[1] = 0ull;
  std::vector<Slot> slots(kThreads);
  for(auto& s : slots) s.value = 0;
  std::vector<uint64_t> successes(kThreads, 0);

  std::atomic<uint32_t> finished(0);
  std::atomic<bool> release(false);
  std::vector<std::thread> threads;
  for(uint32_t t = 0; t < kThreads; ++t) {
    threads.emplace_back([&, t]() {
      pool->GetEpoch()->Protect();
      uint64_t ok = 0;
      for(uint32_t i = 0; i < kIterations; ++i) {
        if(i % 100 == 99) {
          pool->GetEpoch()->Unprotect();
          pool->GetEpoch()->Protect();
        }
        uint64_t a = shared[0].GetValueProtected();
        uint64_t b = shared[1].GetValueProtected();
        Descriptor* d = pool->AllocateDescriptor();
        d->AddEntry((uint64_t*)&shared[0], a, a + 1);
        d->AddEntry((uint64_t*)&shared[1], b, b + 1);
        d->AddPrivateEntry(&slots[t].value, slots[t].value,
                           slots[t].value + 1);
        if(d->MwCAS()) ++ok;
      }
      pool->GetEpoch()->Unprotect();
      successes[t] = ok;
      // Keep the thread (and its TLS) alive until the registry was cleared.
      finished.fetch_add(1);
      while(!release.load()) std::this_thread::yield();
    });
  }
  while(finished.load() != kThreads) std::this_thread::yield();

  uint64_t total = 0;
  for(uint32_t t = 0; t < kThreads; ++t) {
    total += successes[t];
    EXPECT_EQ(successes[t], slots[t].value) << "private word of thread " << t;
  }
  EXPECT_GT(total, 0ull);
  EXPECT_EQ(total, (uint64_t)shared[0]);
  EXPECT_EQ(total, (uint64_t)shared[1]);

  Thread::ClearRegistry(true);
  release.store(true);
  for(auto& th : threads) th.join();
}

#ifdef PMEM
// Memory segment + descriptor pool laid out as in SingleThreadedRecovery so
// that DescriptorPool::Recovery() can be run on it. test_array[0..1] are
// shared words (0), test_array[2..3] are private words (7, 8).
struct PrivateRecoveryFixture {
  unique_ptr_t<char> memory_segment;
  DescriptorPool* pool;
  PMwCASPtr* test_array;

  PrivateRecoveryFixture() {
    auto thread_count = Environment::Get()->GetCoreCount();
    uint64_t segment_size = sizeof(DescriptorPool) +
      sizeof(DescriptorPool::Metadata) +
      sizeof(Descriptor) * kDescriptorPoolSize +
      sizeof(PMwCASPtr) * kTestArraySize;
    memory_segment = alloc_unique<char>(segment_size);
    ::memset(memory_segment.get(), 0, segment_size);
    void* segment_raw = memory_segment.get();
    DescriptorPool::Metadata* metadata =
      (DescriptorPool::Metadata*)segment_raw;
    metadata->descriptor_count = kDescriptorPoolSize;
    metadata->initial_address = (uintptr_t)segment_raw;
    pool = (DescriptorPool*)((char*)segment_raw +
      sizeof(DescriptorPool::Metadata));
    test_array = (PMwCASPtr*)((uintptr_t)segment_raw + sizeof(DescriptorPool) +
      sizeof(DescriptorPool::Metadata) +
      sizeof(Descriptor) * kDescriptorPoolSize);
    new (pool) DescriptorPool(kDescriptorPoolSize, thread_count, false);
    test_array[0] = 0ull;
    test_array[1] = 0ull;
    test_array[2] = 7ull;
    test_array[3] = 8ull;
  }

  uint64_t* Priv(int i) { return (uint64_t*)&test_array[2 + i]; }

  /// Builds the descriptor: 2 shared words (0 -> 1), 2 private words.
  Descriptor* BuildDescriptor() {
    pool->GetEpoch()->Protect();
    Descriptor* d = pool->AllocateDescriptor();
    EXPECT_NE(nullptr, d);
    d->AddEntry((uint64_t*)&test_array[0], 0ull, 1ull);
    d->AddEntry((uint64_t*)&test_array[1], 0ull, 1ull);
    d->AddPrivateEntry(Priv(0), 7ull, kPrivNew0);
    d->AddPrivateEntry(Priv(1), 8ull, kPrivNew1);
    return d;
  }

  void Recover() {
    Thread::ClearRegistry(true);
    pool->Recovery(false);
  }
};

// Crash while Undecided: shared words roll back, private words untouched.
GTEST_TEST(PrivateWordTest, RecoveryUndecided) {
  PrivateRecoveryFixture f;
  Descriptor* d = f.BuildDescriptor();
  EXPECT_FALSE(d->MwCASWithFailure(0, false));
  f.Recover();
  EXPECT_EQ(0ull, (uint64_t)f.test_array[0]);
  EXPECT_EQ(0ull, (uint64_t)f.test_array[1]);
  EXPECT_EQ(7ull, *f.Priv(0));
  EXPECT_EQ(8ull, *f.Priv(1));
  Thread::ClearRegistry(true);
}

// Crash after the outcome was Failed: nothing to redo for private words.
GTEST_TEST(PrivateWordTest, RecoveryFailedLeavesPrivate) {
  PrivateRecoveryFixture f;
  f.test_array[1] = 5ull;  // makes the 2nd shared word fail
  Descriptor* d = f.BuildDescriptor();
  EXPECT_FALSE(d->MwCASWithFailure(0, true));
  f.Recover();
  EXPECT_EQ(0ull, (uint64_t)f.test_array[0]);
  EXPECT_EQ(5ull, (uint64_t)f.test_array[1]);
  EXPECT_EQ(7ull, *f.Priv(0));
  EXPECT_EQ(8ull, *f.Priv(1));
  Thread::ClearRegistry(true);
}

// Crash after Succeeded but before any private word was stored: recovery must
// roll the shared words forward and redo the private words.
GTEST_TEST(PrivateWordTest, RecoverySucceededRedoesPrivate) {
  PrivateRecoveryFixture f;
  Descriptor* d = f.BuildDescriptor();
  EXPECT_FALSE(d->MwCASWithFailure(0, true, 0));
  EXPECT_EQ(7ull, *f.Priv(0));  // not stored yet
  f.Recover();
  EXPECT_EQ(1ull, (uint64_t)f.test_array[0]);
  EXPECT_EQ(1ull, (uint64_t)f.test_array[1]);
  EXPECT_EQ(kPrivNew0, *f.Priv(0));
  EXPECT_EQ(kPrivNew1, *f.Priv(1));
  Thread::ClearRegistry(true);
}

// Crash after the private words were stored but before PrivateDone: the redo is
// idempotent, and repairs private words whose stores did not reach NVM.
GTEST_TEST(PrivateWordTest, RecoveryPrivateWrittenNotDone) {
  PrivateRecoveryFixture f;
  Descriptor* d = f.BuildDescriptor();
  EXPECT_FALSE(d->MwCASWithFailure(0, true, 1));
  EXPECT_EQ(kPrivNew0, *f.Priv(0));
  *f.Priv(0) = 0ull;   // pretend this store was lost with the cache
  f.Recover();
  EXPECT_EQ(1ull, (uint64_t)f.test_array[0]);
  EXPECT_EQ(1ull, (uint64_t)f.test_array[1]);
  EXPECT_EQ(kPrivNew0, *f.Priv(0));
  EXPECT_EQ(kPrivNew1, *f.Priv(1));
  Thread::ClearRegistry(true);
}

// Crash after PrivateDone: private words are durable, recovery must NOT redo
// them (the application may have updated them since); shared words still roll
// forward because the descriptor was not finalized.
GTEST_TEST(PrivateWordTest, RecoveryPrivateDoneNoRedo) {
  PrivateRecoveryFixture f;
  Descriptor* d = f.BuildDescriptor();
  EXPECT_FALSE(d->MwCASWithFailure(0, true, 2));
  EXPECT_EQ(kPrivNew0, *f.Priv(0));
  *f.Priv(0) = 0x1234ull;   // a later, legitimate application update
  f.Recover();
  EXPECT_EQ(1ull, (uint64_t)f.test_array[0]);
  EXPECT_EQ(1ull, (uint64_t)f.test_array[1]);
  EXPECT_EQ(0x1234ull, *f.Priv(0));
  EXPECT_EQ(kPrivNew1, *f.Priv(1));
  Thread::ClearRegistry(true);
}
#endif  // PMEM

#ifdef PMDK
// ---------------------------------------------------------------------------
// Two-process crash tests for the PMDK backend. Run the binary twice:
//   PMWCAS_PMDK_PHASE=write   PMWCAS_PMDK_STAGE=<stage> ./mwcas_tests --gtest_filter=PrivateWordPmdkTest.CrashWriter
//   PMWCAS_PMDK_PHASE=recover PMWCAS_PMDK_STAGE=<stage> ./mwcas_tests --gtest_filter=PrivateWordPmdkTest.Recover
// stage: undecided | failed | succeeded | written | done
// The writer stops in the middle of the MwCAS and _exit()s without closing the
// pool; the recover run re-opens the pool (possibly at another address), runs
// DescriptorPool::Recovery() and checks the words. NOTE: this simulates a
// process crash, not a power failure: unflushed cache lines are NOT lost.
// ---------------------------------------------------------------------------
struct PmdkCrashRoot {
  uint64_t pool_base;
  DescriptorPool* pool;
  uint64_t* words;   // [0,1] shared (0), [2,3] private (7, 8)
};

static std::string PmdkStage() {
  const char* s = getenv("PMWCAS_PMDK_STAGE");
  return s ? s : "";
}

GTEST_TEST(PrivateWordPmdkTest, CrashWriter) {
  const char* phase = getenv("PMWCAS_PMDK_PHASE");
  if(phase == nullptr || std::string(phase) != "write") return;  // not requested
  auto alloc = reinterpret_cast<PMDKAllocator*>(Allocator::Get());
  auto root = reinterpret_cast<PmdkCrashRoot*>(alloc->GetRoot(sizeof(PmdkCrashRoot)));
  alloc->Allocate((void**)&root->pool, sizeof(DescriptorPool));
  alloc->Allocate((void**)&root->words, 4 * sizeof(uint64_t));
  root->pool_base = (uint64_t)alloc->GetPool();
  root->words[0] = 0; root->words[1] = 0; root->words[2] = 7; root->words[3] = 8;
  alloc->PersistPtr(root->words, 4 * sizeof(uint64_t));
  alloc->PersistPtr(root, sizeof(PmdkCrashRoot));
  new (root->pool) DescriptorPool(kDescriptorPoolSize, 1, false);
  alloc->PersistPtr(root->pool, sizeof(DescriptorPool));

  std::string stage = PmdkStage();
  uint64_t* w = root->words;
  if(stage == "failed") { w[1] = 5; alloc->PersistPtr(&w[1], 8); }
  root->pool->GetEpoch()->Protect();
  Descriptor* d = root->pool->AllocateDescriptor();
  d->AddEntry(&w[0], 0ull, 1ull);
  d->AddEntry(&w[1], 0ull, 1ull);
  d->AddPrivateEntry(&w[2], 7ull, kPrivNew0);
  d->AddPrivateEntry(&w[3], 8ull, kPrivNew1);
  if(stage == "undecided")      d->MwCASWithFailure(0, false);
  else if(stage == "failed")    d->MwCASWithFailure(0, true);
  else if(stage == "succeeded") d->MwCASWithFailure(0, true, 0);
  else if(stage == "written") {
    d->MwCASWithFailure(0, true, 1);
    w[2] = 0; alloc->PersistPtr(&w[2], 8);       // this store "was lost"
  } else if(stage == "done") {
    d->MwCASWithFailure(0, true, 2);
    w[2] = 0x1234; alloc->PersistPtr(&w[2], 8);  // a later application update
  } else { FAIL() << "unknown PMWCAS_PMDK_STAGE '" << stage << "'"; }
  printf("writer: pool base 0x%llx, stage %s, crashing now\n",
         (unsigned long long)root->pool_base, stage.c_str());
  fflush(stdout);
  _exit(0);   // no pool close, no destructors: a crash
}

GTEST_TEST(PrivateWordPmdkTest, Recover) {
  const char* phase = getenv("PMWCAS_PMDK_PHASE");
  if(phase == nullptr || std::string(phase) != "recover") return;  // not requested
  auto alloc = reinterpret_cast<PMDKAllocator*>(Allocator::Get());
  auto root = reinterpret_cast<PmdkCrashRoot*>(alloc->GetRoot(sizeof(PmdkCrashRoot)));
  ASSERT_NE(0ull, root->pool_base) << "no writer data in this pool";
  // The root holds raw pointers from the writer process: relocate them.
  int64_t adj = (int64_t)((uint64_t)alloc->GetPool() - root->pool_base);
  printf("recover: old base 0x%llx, new base 0x%llx (%s)\n",
         (unsigned long long)root->pool_base, (unsigned long long)alloc->GetPool(),
         adj ? "RELOCATED" : "same address");
  auto pool = (DescriptorPool*)((char*)root->pool + adj);
  uint64_t* w = (uint64_t*)((char*)root->words + adj);
  pool->Recovery(false);

  std::string stage = PmdkStage();
  if(stage == "undecided" || stage == "failed") {
    EXPECT_EQ(0ull, w[0]);
    EXPECT_EQ(stage == "failed" ? 5ull : 0ull, w[1]);
    EXPECT_EQ(7ull, w[2]);
    EXPECT_EQ(8ull, w[3]);
  } else if(stage == "succeeded" || stage == "written") {
    EXPECT_EQ(1ull, w[0]);
    EXPECT_EQ(1ull, w[1]);
    EXPECT_EQ(kPrivNew0, w[2]);
    EXPECT_EQ(kPrivNew1, w[3]);
  } else if(stage == "done") {
    EXPECT_EQ(1ull, w[0]);
    EXPECT_EQ(1ull, w[1]);
    EXPECT_EQ(0x1234ull, w[2]);   // must NOT be redone
    EXPECT_EQ(kPrivNew1, w[3]);
  } else { FAIL() << "unknown PMWCAS_PMDK_STAGE '" << stage << "'"; }
}
#endif  // PMDK

} // namespace pmwcas

int main(int argc, char** argv) {
  google::InitGoogleLogging(argv[0]);
  ::testing::InitGoogleTest(&argc, argv);
  FLAGS_minloglevel = 2;

#ifdef WIN32
  pmwcas::InitLibrary(pmwcas::DefaultAllocator::Create,
                           pmwcas::DefaultAllocator::Destroy,
                           pmwcas::WindowsEnvironment::Create,
                           pmwcas::WindowsEnvironment::Destroy);
#elif defined(PMDK)
  // With the PMDK backend NVRAM::Flush() casts the global allocator to a
  // PMDKAllocator, so the tests need a PMDK pool as well (the TlsAllocator
  // below crashes in the first Flush). The pool path can be given with
  // PMWCAS_TEST_POOL; the file is re-created for every run. On a machine
  // without persistent memory use a tmpfs file and PMEM_IS_PMEM_FORCE=1.
  const char* pool_path = getenv("PMWCAS_TEST_POOL");
  if(pool_path == nullptr) {
    pool_path = "/mnt/pmem0/mwcas_tests_pool";
  }
  const char* phase = getenv("PMWCAS_PMDK_PHASE");
  if(phase == nullptr || std::string(phase) != "recover") {
    unlink(pool_path);
  }
  pmwcas::InitLibrary(pmwcas::PMDKAllocator::Create(pool_path,
                          "mwcas_test_layout",
                          static_cast<uint64_t>(1024) * 1024 * 1024),
                      pmwcas::PMDKAllocator::Destroy,
                      pmwcas::LinuxEnvironment::Create,
                      pmwcas::LinuxEnvironment::Destroy);
#else
  pmwcas::InitLibrary(pmwcas::TlsAllocator::Create,
                           pmwcas::TlsAllocator::Destroy,
                           pmwcas::LinuxEnvironment::Create,
                           pmwcas::LinuxEnvironment::Destroy);
#endif

  return RUN_ALL_TESTS();
}
