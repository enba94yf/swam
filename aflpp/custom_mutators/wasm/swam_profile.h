#ifndef SWAM_PROFILE_H
#define SWAM_PROFILE_H

#include <stdbool.h>
#include <stdint.h>

#include "swam_scenarios.h"

#ifdef __cplusplus
extern "C" {
#endif


typedef enum {
    SWAM_PROPOSAL_MVP = 1U << 0,       
    SWAM_PROPOSAL_THREADS = 1U << 1,   
    SWAM_PROPOSAL_SIMD = 1U << 2,      
    SWAM_PROPOSAL_BULK = 1U << 3,      
    SWAM_PROPOSAL_MEMORY64 = 1U << 4,  
    SWAM_PROPOSAL_MULTI_MEM = 1U << 5, 
} SwamProposal;

typedef enum {
    SWAM_IPC_SHM,
    SWAM_IPC_FILE,
} SwamIpcKind;


typedef struct {
    const char *name;       
    uint32_t proposals;     
    const SwamOpClass *excluded_opclasses; 
    uint32_t excluded_opclass_count;
    SwamIpcKind marker_ipc; 
    const char *cli_notes;  
} SwamRuntimeProfile;


#define SWAM_PROPOSALS_ALL 0xFFFFFFFFU

const SwamRuntimeProfile *swam_profile_lookup(const char *name);

uint32_t swam_opclass_required_proposal(SwamOpClass op_class);

bool swam_profile_supports_opclass(const SwamRuntimeProfile *profile,
                                   SwamOpClass op_class);

#ifdef __cplusplus
}
#endif

#endif /* SWAM_PROFILE_H */
