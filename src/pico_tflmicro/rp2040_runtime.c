/* SPDX-License-Identifier: Apache-2.0 */
#include "pico_tflmicro/rp2040_runtime.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"

#ifndef TF_LITE_PICO_PARALLEL_MIN_MACS
#define TF_LITE_PICO_PARALLEL_MIN_MACS 4096
#endif
enum { JOB = 1, STOP = 2 };
static bool started, busy;
static pico_tflmicro_job_fn job_function;
static const void *job_argument;
static uint32_t min_macs = TF_LITE_PICO_PARALLEL_MIN_MACS;
static pico_tflmicro_runtime_stats stats;

static bool producer(void) {
  return get_core_num() == 0 && __get_current_exception() == 0;
}

static void worker_main(void) {
  for (;;) {
    const uint32_t command = multicore_fifo_pop_blocking();
    __dmb();
    if (command == STOP) {
      multicore_fifo_push_blocking(0);
      return;
    }
    const int32_t result = job_function(job_argument);
    __dmb();
    multicore_fifo_push_blocking((uint32_t)result);
  }
}

bool pico_tflmicro_worker_start(void) {
  if (!producer() || busy)
    return false;
  if (!started) {
    multicore_reset_core1();
    multicore_launch_core1(worker_main);
    started = true;
    ++stats.launches;
  }
  return true;
}
bool pico_tflmicro_worker_stop(void) {
  if (!producer() || busy)
    return false;
  if (started) {
    multicore_fifo_push_blocking(STOP);
    (void)multicore_fifo_pop_blocking();
    __dmb();
    started = false;
  }
  return true;
}
bool pico_tflmicro_parallel_work(uint64_t macs) {
  return producer() && !busy && macs >= min_macs;
}
bool pico_tflmicro_worker_submit(pico_tflmicro_job_fn function,
                                 const void *argument) {
  if (!function || !pico_tflmicro_worker_start())
    return false;
  job_function = function;
  job_argument = argument;
  busy = true;
  __dmb();
  multicore_fifo_push_blocking(JOB);
  ++stats.jobs;
  return true;
}
int32_t pico_tflmicro_worker_wait(void) {
  if (!producer() || !busy)
    return -1;
  int32_t result = (int32_t)multicore_fifo_pop_blocking();
  __dmb();
  busy = false;
  return result;
}
void pico_tflmicro_set_parallel_threshold(uint32_t macs) {
  if (producer() && !busy)
    min_macs = macs;
}
pico_tflmicro_runtime_stats pico_tflmicro_get_runtime_stats(void) {
  return stats;
}
