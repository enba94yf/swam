OUT ?= libwasmmutator.so

all : $(OUT)

SCENARIO_GEN ?= swam_scenario_gen
SANITY ?= mutator_sanity

# Binaryen dependency configuration.
#
# This project does not vendor Binaryen sources. The build requires:
# - Header: binaryen-c.h
# - Shared library: libbinaryen.so
#
# Configure either:
# - BINARYEN_PATH: path to a Binaryen build directory that contains ./lib/libbinaryen.so
#   and lives under the Binaryen source tree (so ../src/binaryen-c.h exists), or
# - BINARYEN_INC and BINARYEN_LIB: explicit include and library directories.
BINARYEN_PATH   ?=

# Header and library locations. These can be overridden independently.
BINARYEN_INC    ?=
BINARYEN_LIB    ?=

ifneq ($(MAKECMDGOALS),clean)
  ifeq ($(strip $(BINARYEN_INC)),)
    ifneq ($(strip $(BINARYEN_PATH)),)
      BINARYEN_INC := $(BINARYEN_PATH)/../src
    endif
  endif
  ifeq ($(strip $(BINARYEN_LIB)),)
    ifneq ($(strip $(BINARYEN_PATH)),)
      BINARYEN_LIB := $(BINARYEN_PATH)/lib
    endif
  endif

  ifeq ($(strip $(BINARYEN_INC)),)
    $(error Missing Binaryen include path. Set BINARYEN_INC (or set BINARYEN_PATH to a Binaryen build directory).)
  endif
  ifeq ($(strip $(BINARYEN_LIB)),)
    $(error Missing Binaryen library path. Set BINARYEN_LIB (or set BINARYEN_PATH to a Binaryen build directory).)
  endif

  ifeq ($(wildcard $(BINARYEN_INC)/binaryen-c.h),)
    $(error Missing Binaryen headers: expected '$(BINARYEN_INC)/binaryen-c.h'. Set BINARYEN_INC (or BINARYEN_PATH) to a valid Binaryen header directory.)
  endif
  ifeq ($(wildcard $(BINARYEN_INC)/analysis/cfg.h),)
    $(error Missing Binaryen internal headers: expected '$(BINARYEN_INC)/analysis/cfg.h'. This build requires a Binaryen source tree (BINARYEN_INC must point to Binaryen's 'src' directory, or set BINARYEN_PATH to a build directory under the source tree).)
  endif
  ifeq ($(wildcard $(BINARYEN_INC)/ir/parents.h),)
    $(error Missing Binaryen internal headers: expected '$(BINARYEN_INC)/ir/parents.h'. This build requires a Binaryen source tree (BINARYEN_INC must point to Binaryen's 'src' directory, or set BINARYEN_PATH to a build directory under the source tree).)
  endif
  ifeq ($(wildcard $(BINARYEN_LIB)/libbinaryen.so),)
    $(error Missing Binaryen shared library: expected '$(BINARYEN_LIB)/libbinaryen.so'. Set BINARYEN_LIB (or BINARYEN_PATH) to a valid Binaryen lib directory.)
  endif

  INCLUDE_FLAGS   = -I../../include -I. -I$(BINARYEN_INC)

  LDFLAGS	       += -L$(BINARYEN_LIB) -lm -lbinaryen -lstdc++ -Wl,-rpath,$(BINARYEN_LIB)
  CFLAGS         += -fPIC -shared -g $(INCLUDE_FLAGS) -DAFL_SWAM
endif

$(OUT): wasm_mutators.c mutator_func.c helper_func.c init_func.c hash_func.c generator_func.c swam_probe.c swam_exploit.c swam_markers.c swam_strip.c swam_scheduler.c swam_profile.c binaryen_wrapper.cpp binaryen_table_ops.cpp swam_cfg.cpp
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)

$(SCENARIO_GEN): swam_scenario_gen.c swam_probe.c swam_scenarios.h swam_probe.h binaryen_table_ops.cpp
	$(CC) -g $(INCLUDE_FLAGS) swam_scenario_gen.c swam_probe.c binaryen_table_ops.cpp -o $@ $(LDFLAGS)

$(SANITY): mutator_sanity.c $(OUT)
	$(CC) -g $(INCLUDE_FLAGS) -DAFL_SWAM mutator_sanity.c -o $@ -L. -lwasmmutator $(LDFLAGS) -Wl,-rpath,'$$ORIGIN'

clean:
	rm -rf libwasmmutator.so
	rm -rf $(SCENARIO_GEN)
	rm -rf $(SANITY)
