/*
    Stride desktop runtime: runs a compiled Stride program's domains.

    Copyright (C) 2022-2026 Andres Cabrera
    Licensed under the terms of the GNU Affero General Public License v3.
*/

#include "stride_host.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// The floating-point control register, for _FlushDenormals
#if defined(_M_X64) || defined(__x86_64__) || defined(_M_IX86) || \
    (defined(__i386__) && defined(__SSE__))
#include <xmmintrin.h>
#define STRIDE_FP_X86 1
#elif defined(_M_ARM64) || defined(__aarch64__)
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif
#define STRIDE_FP_AARCH64 1
#elif defined(__arm__) && defined(__ARM_FP)
#define STRIDE_FP_ARM32 1
#endif

#if defined(_MSC_VER)
#include <malloc.h>
#endif

namespace {

struct Domain {
  const StrideDomainInfo *info = nullptr;
  void *state = nullptr;
  const StrideDriver *driver = nullptr;
  void *instance = nullptr;
  bool running = false;
  StrideDomainControl control{};
  bool hasControl = false;
  // The rate DomainConfigure gave a domain whose rate is a runtime setting
  bool hasPendingRate = false;
  double pendingRate = 0.0;
  std::mutex mutex; // one control call at a time
};

std::vector<const StrideDriver *> &drivers() {
  static std::vector<const StrideDriver *> registered;
  return registered;
}

std::vector<Domain> &domains() {
  static std::vector<Domain> all;
  return all;
}

std::atomic<bool> g_quit{false};

// Stop and start requests from Stride code (DomainStop, DomainStart). They
// are applied on a control thread, after the requesting domain's tick, so a
// domain can stop itself.
enum class Request { Stop, Start };
struct PendingRequest {
  uint32_t domain;
  Request request;
};
std::mutex g_requestMutex;
std::condition_variable g_requestReady;
std::deque<PendingRequest> g_requests;
std::thread g_controlThread;
bool g_controlRunning = false;

void controlLoop() {
  std::unique_lock<std::mutex> lock(g_requestMutex);
  while (true) {
    g_requestReady.wait(lock,
                        [] { return !g_requests.empty() || !g_controlRunning; });
    if (g_requests.empty() && !g_controlRunning) {
      return;
    }
    PendingRequest next = g_requests.front();
    g_requests.pop_front();
    lock.unlock();
    int result = next.request == Request::Stop
                     ? stride_host_domain_stop(next.domain)
                     : stride_host_domain_start(next.domain);
    if (result != STRIDE_HOST_OK) {
      std::fprintf(stderr, "stride: %s of domain %u failed (%d)\n",
                   next.request == Request::Stop ? "stop" : "start",
                   next.domain, result);
    }
    lock.lock();
  }
}

void queueRequest(uint32_t domain, Request request) {
  std::lock_guard<std::mutex> lock(g_requestMutex);
  // A request held on (a switch that stays on) is queued once
  if (!g_requests.empty() && g_requests.back().domain == domain &&
      g_requests.back().request == request) {
    return;
  }
  g_requests.push_back({domain, request});
  g_requestReady.notify_one();
}

// A Stride String (strideruntime_string's StrideString)
struct StrideStringArg {
  const char *data;
  int32_t length;
};

std::string toString(const StrideStringArg *text) {
  return text && text->data && text->length > 0
             ? std::string(text->data, static_cast<size_t>(text->length))
             : std::string();
}

const StrideDriver *findDriver(const char *name) {
  if (!name) {
    return nullptr;
  }
  for (const auto *driver : drivers()) {
    if (driver && driver->name && std::strcmp(driver->name, name) == 0) {
      return driver;
    }
  }
  return nullptr;
}

void *allocateState(const StrideDomainInfo &info) {
  if (info.state_size == 0) {
    return nullptr;
  }
  size_t alignment = info.state_align < alignof(std::max_align_t)
                         ? alignof(std::max_align_t)
                         : info.state_align;
  size_t size = (info.state_size + alignment - 1) / alignment * alignment;
#if defined(_MSC_VER)
  void *state = _aligned_malloc(size, alignment);
#else
  void *state = std::aligned_alloc(alignment, size);
#endif
  if (state) {
    std::memset(state, 0, size);
  }
  return state;
}

void freeState(void *state) {
#if defined(_MSC_VER)
  _aligned_free(state);
#else
  std::free(state);
#endif
}

// After a setting was configured: a domain's rate setting is also the rate
// its code reads (rate_variable), written before its next reset
int noteConfigured(Domain &domain, const char *setting, double value,
                   int result) {
  if (result == STRIDE_HOST_OK && setting && domain.info &&
      domain.info->rate_setting && domain.info->rate_variable &&
      std::strcmp(setting, domain.info->rate_setting) == 0) {
    domain.hasPendingRate = true;
    domain.pendingRate = value;
  }
  return result;
}

void applyPendingRate(Domain &domain) {
  if (domain.hasPendingRate && domain.info->rate_variable) {
    *domain.info->rate_variable = domain.pendingRate;
  }
}

// After a driver started a domain: it may settle on a nearby rate (an audio
// device), and the domain's code reads the one it runs at
void readDriverRate(Domain &domain) {
  const StrideDomainInfo *info = domain.info;
  double actual = 0.0;
  if (info && info->rate_setting && info->rate_variable && domain.driver &&
      domain.driver->status &&
      domain.driver->status(domain.instance, info->rate_setting, &actual) ==
          STRIDE_HOST_OK &&
      actual > 0 && actual != *info->rate_variable) {
    *info->rate_variable = actual;
  }
}

Domain *domainAt(uint32_t index) {
  auto &all = domains();
  return index < all.size() ? &all[index] : nullptr;
}

void signalHandler(int) { g_quit.store(true); }

} // namespace

extern "C" {

void stride_host_register_driver(const StrideDriver *driver) {
  if (driver && !findDriver(driver->name)) {
    drivers().push_back(driver);
  }
}

int stride_host_start(const StrideDomainInfo *table, uint32_t count) {
  auto &all = domains();
  all = std::vector<Domain>(count);
  int result = STRIDE_HOST_OK;
  for (uint32_t i = 0; i < count; ++i) {
    Domain &domain = all[i];
    domain.info = &table[i];
    domain.state = allocateState(table[i]);
    if (table[i].state_size && !domain.state) {
      std::fprintf(stderr, "stride: no memory for %s\n", table[i].name);
      return STRIDE_HOST_ERROR;
    }
  }
  // Drivers first, so streams that run in load or init (constant inputs)
  // can already configure them
  for (auto &domain : all) {
    if (!domain.info->driver) {
      continue;
    }
    domain.driver = findDriver(domain.info->driver);
    if (!domain.driver) {
      std::fprintf(stderr,
                   "stride: no driver '%s' for %s (its runtime source was "
                   "not built in)\n",
                   domain.info->driver, domain.info->name);
      result = STRIDE_HOST_ERROR;
      continue;
    }
    if (domain.driver->create(domain.info, domain.state, &domain.instance) !=
        STRIDE_HOST_OK) {
      std::fprintf(stderr, "stride: %s could not be set up\n",
                   domain.info->name);
      domain.driver = nullptr;
      result = STRIDE_HOST_ERROR;
    }
  }
  // The values the program's domainSettings give: before load and init, so
  // the domain starts with them (a rate setting is written before reset)
  for (auto &domain : all) {
    if (!domain.driver || !domain.driver->configure) {
      continue;
    }
    for (uint32_t s = 0; s < domain.info->setting_count; ++s) {
      const StrideDomainSetting &setting = domain.info->settings[s];
      if (noteConfigured(domain, setting.name, setting.value,
                         domain.driver->configure(domain.instance, setting.name,
                                                  setting.value)) !=
          STRIDE_HOST_OK) {
        std::fprintf(stderr, "stride: %s does not take %s = %g\n",
                     domain.info->name, setting.name, setting.value);
        result = STRIDE_HOST_ERROR;
      }
    }
    // Known before init, so init's reset already uses the rate
    applyPendingRate(domain);
    domain.hasPendingRate = false;
  }
  {
    std::lock_guard<std::mutex> lock(g_requestMutex);
    g_controlRunning = true;
  }
  g_controlThread = std::thread(controlLoop);
  // load, then init (init calls load again, which runs only once)
  for (auto &domain : all) {
    if (domain.info->load) {
      domain.info->load(domain.state);
    }
  }
  for (auto &domain : all) {
    if (domain.info->init) {
      domain.info->init(domain.state);
    }
  }
  // A rate configured while initializing: the domain's code uses it from
  // the start, so it is reset again with it
  for (auto &domain : all) {
    if (domain.hasPendingRate && domain.info->rate_variable) {
      applyPendingRate(domain);
      if (domain.info->reset) {
        domain.info->reset(domain.state);
      }
    }
  }
  // One-shot domains run once now
  for (auto &domain : all) {
    if (domain.info->default_rate < 0 && !domain.info->driver &&
        domain.info->process) {
      domain.info->process(domain.state);
    }
  }
  for (auto &domain : all) {
    // The main-thread driver starts in stride_host_run_main
    if (!domain.driver || domain.driver->run) {
      continue;
    }
    if (domain.driver->start(domain.instance) == STRIDE_HOST_OK) {
      domain.running = true;
      readDriverRate(domain);
    } else {
      std::fprintf(stderr, "stride: %s could not start\n", domain.info->name);
      result = STRIDE_HOST_ERROR;
    }
  }
  return result;
}

void stride_host_run_main(void) {
  for (auto &domain : domains()) {
    if (domain.driver && domain.driver->run) {
      domain.running = true;
      domain.driver->run(domain.instance);
      domain.running = false;
      return;
    }
  }
  // A program whose domains no driver runs (only one-shot domains, or
  // domains the application steps) has finished
  bool anyDriven = false;
  for (const auto &domain : domains()) {
    anyDriven = anyDriven || domain.driver != nullptr;
  }
  while (anyDriven && !g_quit.load()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
}

void stride_host_stop(void) {
  {
    std::lock_guard<std::mutex> lock(g_requestMutex);
    g_controlRunning = false;
    g_requests.clear();
    g_requestReady.notify_one();
  }
  if (g_controlThread.joinable()) {
    g_controlThread.join();
  }
  auto &all = domains();
  for (uint32_t i = 0; i < all.size(); ++i) {
    stride_host_domain_stop(i);
  }
  for (auto &domain : all) {
    if (domain.driver && domain.instance) {
      domain.driver->destroy(domain.instance);
    }
    domain.instance = nullptr;
    freeState(domain.state);
    domain.state = nullptr;
  }
  all.clear();
}

void stride_host_request_quit(void) { g_quit.store(true); }

int stride_host_quit_requested(void) { return g_quit.load() ? 1 : 0; }

namespace {

// x86: MXCSR FTZ (results) and DAZ (inputs). ARM: FZ in FPCR (AArch64) or
// FPSCR (32-bit), which covers both.
#if STRIDE_FP_X86
constexpr uint64_t kFlushBits = 0x8040;
uint64_t readFloatControl() { return _mm_getcsr(); }
void writeFloatControl(uint64_t bits) {
  _mm_setcsr(static_cast<unsigned int>(bits));
}
#elif STRIDE_FP_AARCH64
constexpr uint64_t kFlushBits = uint64_t(1) << 24;
#if defined(_MSC_VER) && !defined(__clang__)
constexpr int kFpcr = ARM64_SYSREG(3, 3, 4, 4, 0);
uint64_t readFloatControl() { return _ReadStatusReg(kFpcr); }
void writeFloatControl(uint64_t bits) {
  _WriteStatusReg(kFpcr, static_cast<__int64>(bits));
}
#else
uint64_t readFloatControl() {
  uint64_t bits;
  __asm__ volatile("mrs %0, fpcr" : "=r"(bits));
  return bits;
}
void writeFloatControl(uint64_t bits) {
  __asm__ volatile("msr fpcr, %0" : : "r"(bits));
}
#endif
#elif STRIDE_FP_ARM32
constexpr uint64_t kFlushBits = uint64_t(1) << 24;
uint64_t readFloatControl() {
  uint32_t bits;
  __asm__ volatile("vmrs %0, fpscr" : "=r"(bits));
  return bits;
}
void writeFloatControl(uint64_t bits) {
  uint32_t value = static_cast<uint32_t>(bits);
  __asm__ volatile("vmsr fpscr, %0" : : "r"(value));
}
#endif

} // namespace

int stride_host_can_flush_denormals(void) {
#if STRIDE_FP_X86 || STRIDE_FP_AARCH64 || STRIDE_FP_ARM32
  return 1;
#else
  return 0;
#endif
}

StrideFloatMode stride_host_flush_denormals(int on) {
  StrideFloatMode previous = {0, 0};
#if STRIDE_FP_X86 || STRIDE_FP_AARCH64 || STRIDE_FP_ARM32
  previous.bits = readFloatControl();
  previous.valid = 1;
  writeFloatControl(on ? (previous.bits | kFlushBits)
                       : (previous.bits & ~kFlushBits));
#else
  (void)on;
#endif
  return previous;
}

void stride_host_restore_float_mode(StrideFloatMode mode) {
#if STRIDE_FP_X86 || STRIDE_FP_AARCH64 || STRIDE_FP_ARM32
  if (mode.valid) {
    writeFloatControl(mode.bits);
  }
#else
  (void)mode;
#endif
}

void stride_host_install_signal_handlers(void) {
  std::signal(SIGINT, signalHandler);
  std::signal(SIGTERM, signalHandler);
}

int stride_host_domain_index(const char *name) {
  auto &all = domains();
  for (uint32_t i = 0; name && i < all.size(); ++i) {
    if (all[i].info && std::strcmp(all[i].info->name, name) == 0) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

int stride_host_domain_stop(uint32_t index) {
  Domain *domain = domainAt(index);
  if (!domain) {
    return STRIDE_HOST_NO_DOMAIN;
  }
  std::lock_guard<std::mutex> lock(domain->mutex);
  if (domain->hasControl) {
    return domain->control.stop ? domain->control.stop(domain->control.user)
                                : STRIDE_HOST_NO_CONTROL;
  }
  if (!domain->driver) {
    return STRIDE_HOST_NO_CONTROL;
  }
  if (!domain->running) {
    return STRIDE_HOST_OK;
  }
  // onStop runs in the domain, before the driver stops calling process
  if (domain->info->stop) {
    domain->info->stop(domain->state);
  }
  int result = domain->driver->stop(domain->instance);
  if (result == STRIDE_HOST_OK) {
    domain->running = false;
  }
  return result;
}

int stride_host_domain_start(uint32_t index) {
  Domain *domain = domainAt(index);
  if (!domain) {
    return STRIDE_HOST_NO_DOMAIN;
  }
  std::lock_guard<std::mutex> lock(domain->mutex);
  if (domain->hasControl) {
    return domain->control.start ? domain->control.start(domain->control.user)
                                 : STRIDE_HOST_NO_CONTROL;
  }
  if (!domain->driver) {
    return STRIDE_HOST_NO_CONTROL;
  }
  if (domain->running) {
    return STRIDE_HOST_OK;
  }
  // A restarted domain starts clean, at its new rate: defaults, then onReset
  applyPendingRate(*domain);
  if (domain->info->reset) {
    domain->info->reset(domain->state);
  }
  int result = domain->driver->start(domain->instance);
  if (result == STRIDE_HOST_OK) {
    domain->running = true;
    readDriverRate(*domain);
  }
  return result;
}

int stride_host_domain_configure(uint32_t index, const char *setting,
                                 double value) {
  Domain *domain = domainAt(index);
  if (!domain) {
    return STRIDE_HOST_NO_DOMAIN;
  }
  std::lock_guard<std::mutex> lock(domain->mutex);
  if (domain->hasControl) {
    return domain->control.configure
               ? noteConfigured(*domain, setting, value,
                                domain->control.configure(domain->control.user,
                                                          setting, value))
               : STRIDE_HOST_NO_CONTROL;
  }
  if (!domain->driver || !domain->driver->configure) {
    return STRIDE_HOST_NO_CONTROL;
  }
  return noteConfigured(
      *domain, setting, value,
      domain->driver->configure(domain->instance, setting, value));
}

int stride_host_domain_status(uint32_t index, const char *setting,
                              double *value) {
  Domain *domain = domainAt(index);
  if (!domain || !value) {
    return STRIDE_HOST_NO_DOMAIN;
  }
  std::lock_guard<std::mutex> lock(domain->mutex);
  if (domain->hasControl) {
    return domain->control.status
               ? domain->control.status(domain->control.user, setting, value)
               : STRIDE_HOST_NO_CONTROL;
  }
  if (!domain->driver || !domain->driver->status) {
    return STRIDE_HOST_NO_CONTROL;
  }
  return domain->driver->status(domain->instance, setting, value);
}

int stride_host_domain_running(uint32_t index) {
  Domain *domain = domainAt(index);
  return domain && domain->running ? 1 : 0;
}

double stride_host_domain_rate(uint32_t index) {
  Domain *domain = domainAt(index);
  if (!domain || !domain->info) {
    return std::numeric_limits<double>::quiet_NaN();
  }
  const StrideDomainInfo *info = domain->info;
  // What the driver runs it at, when it says (not while it is being
  // stopped): its "rate" (an audio block domain's is blocks per second),
  // else the value of its rate setting
  {
    std::unique_lock<std::mutex> lock(domain->mutex, std::try_to_lock);
    if (lock.owns_lock()) {
      for (const char *setting : {"rate", info->rate_setting}) {
        if (!setting) {
          continue;
        }
        double value = 0.0;
        int result = STRIDE_HOST_NO_CONTROL;
        if (domain->hasControl && domain->control.status) {
          result =
              domain->control.status(domain->control.user, setting, &value);
        } else if (domain->driver && domain->driver->status) {
          result = domain->driver->status(domain->instance, setting, &value);
        }
        if (result == STRIDE_HOST_OK && value > 0) {
          return value;
        }
      }
    }
  }
  return info->default_rate;
}

void *stride_host_domain_state(uint32_t index) {
  Domain *domain = domainAt(index);
  return domain ? domain->state : nullptr;
}

void stride_host_set_domain_control(uint32_t index,
                                    const StrideDomainControl *control) {
  Domain *domain = domainAt(index);
  if (!domain) {
    return;
  }
  std::lock_guard<std::mutex> lock(domain->mutex);
  domain->hasControl = control != nullptr;
  domain->control = control ? *control : StrideDomainControl{};
}

/* Called by the Desktop framework's DomainStop, DomainStart and
   DomainConfigure (Control.stride). Nothing happens while `enable` is off.
   operation: 0 stop, 1 start, 2 configure. Stop and start are queued and
   applied after the calling domain's tick; configure stores the value for
   the domain's next start. Returns STRIDE_HOST_OK or an error. */
int32_t __stride_host_domain_request(bool enable, int32_t operation,
                                     const StrideStringArg *domainName,
                                     const StrideStringArg *setting,
                                     double value) {
  if (!enable) {
    return STRIDE_HOST_OK;
  }
  const int index = stride_host_domain_index(toString(domainName).c_str());
  if (index < 0) {
    return STRIDE_HOST_NO_DOMAIN;
  }
  switch (operation) {
  case 0:
    queueRequest(static_cast<uint32_t>(index), Request::Stop);
    return STRIDE_HOST_OK;
  case 1:
    queueRequest(static_cast<uint32_t>(index), Request::Start);
    return STRIDE_HOST_OK;
  case 2: {
    Domain *domain = domainAt(static_cast<uint32_t>(index));
    // From inside the domain while it is being stopped: try again next tick
    std::unique_lock<std::mutex> lock(domain->mutex, std::try_to_lock);
    if (!lock.owns_lock()) {
      return STRIDE_HOST_ERROR;
    }
    const std::string name = toString(setting);
    if (domain->hasControl) {
      return domain->control.configure
                 ? noteConfigured(*domain, name.c_str(), value,
                                  domain->control.configure(
                                      domain->control.user, name.c_str(),
                                      value))
                 : STRIDE_HOST_NO_CONTROL;
    }
    if (!domain->driver || !domain->driver->configure) {
      return STRIDE_HOST_NO_CONTROL;
    }
    return noteConfigured(
        *domain, name.c_str(), value,
        domain->driver->configure(domain->instance, name.c_str(), value));
  }
  default:
    return STRIDE_HOST_ERROR;
  }
}

/* DomainStatus: "running" (1 or 0) or a setting's value in use. NaN when it
   cannot be read right now. */
double __stride_host_domain_query(const StrideStringArg *domainName,
                                  const StrideStringArg *setting) {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const int index = stride_host_domain_index(toString(domainName).c_str());
  if (index < 0) {
    return nan;
  }
  const std::string name = toString(setting);
  if (name == "rate") {
    return stride_host_domain_rate(static_cast<uint32_t>(index));
  }
  Domain *domain = domainAt(static_cast<uint32_t>(index));
  std::unique_lock<std::mutex> lock(domain->mutex, std::try_to_lock);
  if (!lock.owns_lock()) {
    return nan;
  }
  if (name == "running" && !domain->hasControl) {
    return domain->running ? 1.0 : 0.0;
  }
  double value = nan;
  int result = STRIDE_HOST_NO_CONTROL;
  if (domain->hasControl && domain->control.status) {
    result = domain->control.status(domain->control.user, name.c_str(), &value);
  } else if (domain->driver && domain->driver->status) {
    result = domain->driver->status(domain->instance, name.c_str(), &value);
  }
  return result == STRIDE_HOST_OK ? value : nan;
}

} // extern "C"
