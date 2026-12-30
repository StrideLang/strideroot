/*
    Stride desktop runtime: runs a compiled Stride program's domains.

    Copyright (C) 2022-2026 Andres Cabrera
    Licensed under the terms of the GNU Affero General Public License v3.
*/

/* A program compiled by Stride exports a table of its domains
 * (stride_domain_table.h). This runtime starts each domain with the driver
 * the domain names (driver), and lets the program or the application stop,
 * reconfigure and restart a domain while the program runs.
 *
 * A driver is a small C or C++ file that registers itself
 * (stride_host_register_driver) from a static initializer, so a build
 * compiles only the drivers its program uses.
 *
 * Typical main():
 *
 *   int main(void) {
 *     stride_host_install_signal_handlers();      // Ctrl+C stops the program
 *     if (stride_host_start(stride_program_domains,
 *                           stride_program_domain_count) != 0)
 *       return 1;
 *     stride_host_run_main();   // the main-thread domain, until stopped
 *     stride_host_stop();
 *     return 0;
 *   }
 */

#ifndef STRIDE_HOST_H
#define STRIDE_HOST_H

#include <stdint.h>

#include "stride_domain_table.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Results of the functions below */
enum {
  STRIDE_HOST_OK = 0,
  STRIDE_HOST_ERROR = -1,         /* the driver could not do it */
  STRIDE_HOST_NO_DOMAIN = -2,     /* no such domain */
  STRIDE_HOST_NO_CONTROL = -3,    /* the domain has no driver or control */
  STRIDE_HOST_NO_SETTING = -4,    /* the domain has no such setting */
  STRIDE_HOST_OUT_OF_RANGE = -5   /* the value is not allowed */
};

/* What runs a domain. instance is the driver's own data for one domain. */
typedef struct StrideDriver {
  const char *name; /* as in _domainDefinition's driver */
  /* Prepares to run the domain (does not start it). */
  int (*create)(const StrideDomainInfo *domain, void *state, void **instance);
  int (*start)(void *instance);
  int (*stop)(void *instance); /* returns once process no longer runs */
  /* setting is a resourceConfiguration name, such as "_AudioDeviceRate" */
  int (*configure)(void *instance, const char *setting, double value);
  int (*status)(void *instance, const char *setting, double *value);
  void (*destroy)(void *instance);
  /* For the main-thread driver: runs the domain on the calling thread until
     stride_host_request_quit(). NULL for other drivers. */
  void (*run)(void *instance);
} StrideDriver;

/* Called by each driver's file before main() */
void stride_host_register_driver(const StrideDriver *driver);

/* Allocates each domain's state, runs load and init, runs one-shot domains
   (rate -1) once, and starts each domain that has a driver. */
int stride_host_start(const StrideDomainInfo *domains, uint32_t count);
/* Runs the domain whose driver runs on the main thread, if there is one,
   else waits; returns after stride_host_request_quit(). */
void stride_host_run_main(void);
/* Stops every running domain (running its onStop) and frees state. */
void stride_host_stop(void);
/* Makes stride_host_run_main() return. Safe from any thread or a signal. */
void stride_host_request_quit(void);
int stride_host_quit_requested(void);

/* The floating-point mode of the calling thread (the _FlushDenormals
   setting). Drivers call these on the thread that runs a domain.

   stride_host_flush_denormals(on) makes the thread treat subnormal numbers
   as zero (on) or as IEEE numbers (off), and returns the mode it replaced,
   for stride_host_restore_float_mode. On a processor without such a mode it
   changes nothing; stride_host_can_flush_denormals() is 0 there. */
typedef struct StrideFloatMode {
  uint64_t bits; /* the control register as it was */
  int valid;     /* 0 when nothing was changed */
} StrideFloatMode;
int stride_host_can_flush_denormals(void);
StrideFloatMode stride_host_flush_denormals(int on);
void stride_host_restore_float_mode(StrideFloatMode mode);
/* Ctrl+C (and SIGTERM) call stride_host_request_quit() */
void stride_host_install_signal_handlers(void);

/* Domain control, by index in the table or by name */
int stride_host_domain_index(const char *name); /* -1 when absent */
int stride_host_domain_stop(uint32_t domain);
int stride_host_domain_start(uint32_t domain);
int stride_host_domain_configure(uint32_t domain, const char *setting,
                                 double value);
int stride_host_domain_status(uint32_t domain, const char *setting,
                              double *value);
int stride_host_domain_running(uint32_t domain);
/* The rate a domain runs at now, in ticks per second. The table's
   default_rate is only the rate it starts with: a domain whose rate is a
   runtime setting runs at the rate DomainConfigure gave it once restarted,
   and a driver may settle on a nearby rate (an audio device). NaN when there
   is no such domain. */
double stride_host_domain_rate(uint32_t domain);
/* The state block the runtime allocated for a domain */
void *stride_host_domain_state(uint32_t domain);

/* For a domain the application runs itself (a library build, or a domain
   without driver): the application's own control functions. */
typedef struct StrideDomainControl {
  int (*stop)(void *user);
  int (*start)(void *user);
  int (*configure)(void *user, const char *setting, double value);
  int (*status)(void *user, const char *setting, double *value);
  void *user;
} StrideDomainControl;
void stride_host_set_domain_control(uint32_t domain,
                                    const StrideDomainControl *control);

#ifdef __cplusplus
}
#endif

#endif /* STRIDE_HOST_H */
