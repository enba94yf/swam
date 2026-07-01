#ifndef SWAM_SCHEDULER_H
#define SWAM_SCHEDULER_H

#include <stdbool.h>
#include <stdint.h>

#include "swam_scenarios.h"
#include "swam_profile.h"

#ifdef __cplusplus
extern "C" {
#endif


typedef struct SwamScheduler SwamScheduler;


typedef enum {
    SWAM_SCHED_INSTANTIATE_FAIL, 
    SWAM_SCHED_NOT_REACHED,      
    SWAM_SCHED_REACHED_TRAPPED,   
    SWAM_SCHED_REACHED_COMPLETED, 
} SwamSchedOutcome;


SwamScheduler *swam_scheduler_create(uint32_t num_scenarios);

void swam_scheduler_set_proposals(SwamScheduler *sched, uint32_t proposals_mask);

void swam_scheduler_set_profile(SwamScheduler *sched,
                                const SwamRuntimeProfile *profile);

uint32_t swam_scheduler_active_count(const SwamScheduler *sched);

uint32_t swam_scheduler_select(SwamScheduler *sched, void *afl);

void swam_scheduler_update(SwamScheduler *sched, uint32_t scenario_id,
                           SwamSchedOutcome outcome);

uint32_t swam_scheduler_scenario_selected(const SwamScheduler *sched,
                                          uint32_t scenario_id);

uint32_t swam_scheduler_scenario_reached(const SwamScheduler *sched,
                                         uint32_t scenario_id);

uint32_t swam_scheduler_scenario_completed(const SwamScheduler *sched,
                                           uint32_t scenario_id);

uint64_t swam_scheduler_total_selected(const SwamScheduler *sched);

void swam_scheduler_destroy(SwamScheduler *sched);

#ifdef __cplusplus
}
#endif

#endif /* SWAM_SCHEDULER_H */
