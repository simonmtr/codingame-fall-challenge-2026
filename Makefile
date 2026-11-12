# Build and test entry points. Run `make help` for the list.
CXX      ?= c++
CXXFLAGS ?= -std=c++17 -O2 -w
BUILD    := build

# The exact single file submitted to CodinGame as the final bot (submission 41645398, Gold league).
FINAL := versions/submitted_41645398_v6-open-nopath-tri14-unit16.cpp

.PHONY: help bot sim arena batch smoke clean

help:
	@echo "make bot     compile the final submitted bot to $(BUILD)/bot (reads the game on stdin, like CodinGame)"
	@echo "make sim     build the local match runner sim/sim"
	@echo "make arena   build the arena (needs libcurl); run arena/arena, then open http://127.0.0.1:8787"
	@echo "make batch   build the batch engine batch/batch (thousands of reproducible games in one process)"
	@echo "make smoke   build the bot and play it against a random bot, fail on a crash or timeout"
	@echo "make clean   remove $(BUILD)/"

bot: $(BUILD)/bot

$(BUILD)/bot: $(FINAL) | $(BUILD)
	$(CXX) $(CXXFLAGS) -o $@ $<

$(BUILD)/rnd: bots/rnd.cpp bots/api.h sim/engine.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -o $@ $<

sim: sim/sim

sim/sim: sim/sim.cpp sim/engine.h
	$(CXX) $(CXXFLAGS) -o $@ $<

arena:
	sh arena/build.sh

batch:
	sh batch/build.sh

smoke: $(BUILD)/bot $(BUILD)/rnd sim/sim
	sh tools/smoke_test.sh $(BUILD)/bot $(BUILD)/rnd

$(BUILD):
	mkdir -p $@

clean:
	rm -rf $(BUILD)
