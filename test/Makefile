RACK_DIR ?= ../../Rack-SDK

strata_test: strata_test.cpp ../src/Strata.cpp ../src/layout.hpp
	$(CXX) -std=c++17 -O1 -g -Wall -I$(RACK_DIR)/include -I$(RACK_DIR)/dep/include -I../src \
		strata_test.cpp -o $@ -L$(RACK_DIR) -lRack -Wl,-rpath,$(abspath $(RACK_DIR))

run: strata_test
	./strata_test

clean:
	rm -f strata_test

.PHONY: run clean
