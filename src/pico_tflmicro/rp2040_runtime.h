/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PICO_TFLMICRO_RP2040_RUNTIME_H
#define PICO_TFLMICRO_RP2040_RUNTIME_H

#include <stdbool.h>
#include <stdint.h>

#ifndef TF_LITE_PICO_PERSISTENT_WORKER
#define TF_LITE_PICO_PERSISTENT_WORKER 0
#endif
#if defined(PICO_RP2040) && PICO_RP2040 && TF_LITE_PICO_PERSISTENT_WORKER
#define ARM_NN_RP2040_WORKER 1
#else
#define ARM_NN_RP2040_WORKER 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef int32_t (*pico_tflmicro_job_fn)(const void *argument);
typedef struct {
  uint32_t launches, jobs;
} pico_tflmicro_runtime_stats;

bool pico_tflmicro_worker_start(void);
bool pico_tflmicro_worker_stop(void);
bool pico_tflmicro_parallel_work(uint64_t multiply_accumulates);
bool pico_tflmicro_worker_submit(pico_tflmicro_job_fn function,
                                 const void *argument);
int32_t pico_tflmicro_worker_wait(void);
void pico_tflmicro_set_parallel_threshold(uint32_t multiply_accumulates);
pico_tflmicro_runtime_stats pico_tflmicro_get_runtime_stats(void);

#ifdef __cplusplus
}
#endif
#endif
