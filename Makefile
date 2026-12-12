PYTHON ?= .venv/bin/python
NS3_DIR ?= $(HOME)/ns-3.49
NS3_TEST_RUNNER ?= $(firstword $(wildcard $(NS3_DIR)/build/utils/ns3.*-test-runner*))
EXP ?= exp1_baseline
RUNS ?= 3
JOBS ?= 4
DATA_DIR ?= data
FIG_DIR ?= figures/$(EXP)
RUN_FLAGS ?=
EVIDENCE_FLAGS ?=

.PHONY: check sync-ns3 check-ns3 evidence reproduce

check:
	$(PYTHON) sim/experiment_config.py
	$(PYTHON) -m unittest discover -s checks

sync-ns3:
	$(PYTHON) sim/sync_ns3_mod.py --ns3-dir "$(NS3_DIR)"

check-ns3:
	@test -x "$(NS3_TEST_RUNNER)" || { printf '%s\n' 'ns-3 test runner missing. Build ns-3 with tests enabled or set NS3_TEST_RUNNER.' >&2; exit 1; }
	"$(NS3_TEST_RUNNER)" --suite=pie-queue-disc
	"$(NS3_TEST_RUNNER)" --suite=fq-pie-queue-disc
	"$(NS3_TEST_RUNNER)" --suite=sfa-pie-queue-disc

evidence:
	$(PYTHON) checks/experiment_evidence.py --exp "$(EXP)" --data-dir "$(DATA_DIR)" $(EVIDENCE_FLAGS)

reproduce: check
	$(PYTHON) sim/run_experiment.py --exp "$(EXP)" --runs "$(RUNS)" --jobs "$(JOBS)" --ns3-dir "$(NS3_DIR)" --data-dir "$(DATA_DIR)" $(RUN_FLAGS)
	$(MAKE) evidence
	$(PYTHON) analysis/run_plots.py --exp "$(EXP)" --data-dir "$(DATA_DIR)" --out-dir "$(FIG_DIR)"
