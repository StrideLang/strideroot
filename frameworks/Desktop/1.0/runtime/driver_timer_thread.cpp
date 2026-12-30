/*
    Stride desktop runtime: the "timerThread" driver.

    Runs a domain on a thread of its own at the domain's rate. The rate is
    the _TimerRate setting (DomainConfigure), applied when the domain starts.
    With _FlushDenormals on, the thread treats subnormal numbers as zero.

    Copyright (C) 2022-2026 Andres Cabrera
    Licensed under the terms of the GNU Affero General Public License v3.
*/

#include "stride_host.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <timeapi.h>
#ifdef _MSC_VER
#pragma comment(lib, "winmm.lib")
#endif
#endif

namespace {

struct TimerThread {
  const StrideDomainInfo *domain;
  void *state;
  double rate;        // applied on start
  double pendingRate; // set by configure
  bool flush = false; // _FlushDenormals, applied on start
  bool pendingFlush = false;
  std::atomic<bool> running{false};
  std::thread thread;
};

int create(const StrideDomainInfo *domain, void *state, void **instance) {
  double rate = domain->default_rate > 0 ? domain->default_rate : 1000.0;
  *instance = new TimerThread{domain, state, rate, rate};
  return STRIDE_HOST_OK;
}

void loop(TimerThread *timer) {
  using clock = std::chrono::steady_clock;
#ifdef _WIN32
  timeBeginPeriod(1); // 1 ms sleeps instead of the default ~15 ms
#endif
  // The thread is the domain's own, so its mode lasts until it ends
  if (timer->flush) {
    stride_host_flush_denormals(1);
  }
  const auto period = std::chrono::duration_cast<clock::duration>(
      std::chrono::duration<double>(1.0 / timer->rate));
  auto next = clock::now();
  while (timer->running.load()) {
    // Ticks that are due run now, so the rate stays right on average even
    // when a sleep lasts longer than asked
    auto now = clock::now();
    if (now - next > std::chrono::milliseconds(200)) {
      next = now; // fell far behind (a breakpoint, a suspended machine)
    }
    while (next <= now && timer->running.load()) {
      timer->domain->process(timer->state);
      next += period;
    }
    std::this_thread::sleep_until(next);
  }
#ifdef _WIN32
  timeEndPeriod(1);
#endif
}

int start(void *instance) {
  auto *timer = static_cast<TimerThread *>(instance);
  if (timer->running.load()) {
    return STRIDE_HOST_OK;
  }
  timer->rate = timer->pendingRate;
  timer->flush = timer->pendingFlush;
  timer->running.store(true);
  timer->thread = std::thread(loop, timer);
  return STRIDE_HOST_OK;
}

int stop(void *instance) {
  auto *timer = static_cast<TimerThread *>(instance);
  timer->running.store(false);
  if (timer->thread.joinable() &&
      timer->thread.get_id() != std::this_thread::get_id()) {
    timer->thread.join();
  } else if (timer->thread.joinable()) {
    timer->thread.detach(); // stopped from its own process
  }
  return STRIDE_HOST_OK;
}

int configure(void *instance, const char *setting, double value) {
  auto *timer = static_cast<TimerThread *>(instance);
  if (setting && std::strcmp(setting, "_TimerRate") == 0) {
    if (!(value > 0)) {
      return STRIDE_HOST_OUT_OF_RANGE;
    }
    timer->pendingRate = value;
    return STRIDE_HOST_OK;
  }
  if (setting && std::strcmp(setting, "_FlushDenormals") == 0) {
    if ((value != 0.0 && value != 1.0) ||
        (value == 1.0 && !stride_host_can_flush_denormals())) {
      return STRIDE_HOST_OUT_OF_RANGE;
    }
    timer->pendingFlush = value == 1.0;
    return STRIDE_HOST_OK;
  }
  return STRIDE_HOST_NO_SETTING;
}

int status(void *instance, const char *setting, double *value) {
  auto *timer = static_cast<TimerThread *>(instance);
  if (!setting) {
    return STRIDE_HOST_NO_SETTING;
  }
  if (std::strcmp(setting, "running") == 0) {
    *value = timer->running.load() ? 1.0 : 0.0;
  } else if (std::strcmp(setting, "_TimerRate") == 0) {
    *value = timer->rate;
  } else if (std::strcmp(setting, "_FlushDenormals") == 0) {
    *value = timer->flush ? 1.0 : 0.0;
  } else {
    return STRIDE_HOST_NO_SETTING;
  }
  return STRIDE_HOST_OK;
}

void destroy(void *instance) {
  stop(instance);
  delete static_cast<TimerThread *>(instance);
}

const StrideDriver kDriver = {"timerThread", create, start,   stop,
                              configure,     status, destroy, nullptr};
const bool kRegistered = (stride_host_register_driver(&kDriver), true);

} // namespace
