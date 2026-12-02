// Headless behaviour tests for Strata. Links against libRack from the SDK.
// Build and run: make -C test RACK_DIR=<path to Rack-SDK>
#include "../src/Strata.cpp"

#include <cstdio>
#include <vector>

Plugin* pluginInstance = nullptr;

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const float SR = 48000.f;

struct Rig {
	Strata m;
	long frame = 0;

	void connectIn(int id, float v) { m.inputs[id].channels = 1; m.inputs[id].setVoltage(v); }
	void disconnectIn(int id) { m.inputs[id].channels = 0; m.inputs[id].setVoltage(0.f); }
	void connectOut(int id) { m.outputs[id].channels = 1; }  // as the engine does on cable connect
	void set(int id, float v) { m.params[id].setValue(v); }

	void run(int samples) {
		for (int i = 0; i < samples; i++) {
			Module::ProcessArgs a;
			a.sampleRate = SR;
			a.sampleTime = 1.f / SR;
			a.frame = frame++;
			m.process(a);
		}
	}

	// One clock pulse: high for `high` samples, low for `low` samples. Returns the step read while high.
	int pulse(int c, int high = 240, int low = 4560) {
		m.inputs[Strata::CLK_INPUT + c].setVoltage(10.f);
		run(high);
		int s = m.ch[c].step;
		m.inputs[Strata::CLK_INPUT + c].setVoltage(0.f);
		run(low);
		return s;
	}

	std::vector<int> steps(int c, int n) {
		std::vector<int> v;
		for (int i = 0; i < n; i++)
			v.push_back(pulse(c) + 1);
		return v;
	}
};

static std::string str(const std::vector<int>& v) {
	std::string s;
	for (int x : v) s += std::to_string(x) + " ";
	return s;
}

static void expectSteps(const char* name, const std::vector<int>& got, const std::vector<int>& want) {
	CHECK(got == want, "%s: got [%s] want [%s]", name, str(got).c_str(), str(want).c_str());
	if (got == want) std::printf("ok   %s: %s\n", name, str(got).c_str());
}

int main() {
	random::init();

	{
		Rig r;
		r.connectIn(Strata::CLK_INPUT + 0, 0.f);
		r.connectIn(Strata::RESET_INPUT + 0, 0.f);
		// The first clock after power-up plays the start step.
		expectSteps("forward", r.steps(0, 10), {1, 2, 3, 4, 5, 6, 7, 8, 1, 2});
	}
	{
		Rig r;
		r.connectIn(Strata::CLK_INPUT + 0, 0.f);
		r.set(Strata::STEP_MODE_PARAM + 2, STEP_SKIP);
		r.set(Strata::STEP_MODE_PARAM + 5, STEP_SKIP);
		expectSteps("skip 3 and 6", r.steps(0, 8), {1, 2, 4, 5, 7, 8, 1, 2});
	}
	{
		Rig r;
		r.connectIn(Strata::CLK_INPUT + 0, 0.f);
		r.set(Strata::START_PARAM + 0, 2);   // start 3
		r.set(Strata::LENGTH_PARAM + 0, 3);  // length 4
		r.connectIn(Strata::RESET_INPUT + 0, 10.f);
		r.run(10);
		r.m.inputs[Strata::RESET_INPUT + 0].setVoltage(0.f);
		r.run(100);
		expectSteps("start 3 length 4", r.steps(0, 9), {4, 5, 6, 3, 4, 5, 6, 3, 4});
		r.set(Strata::DIR_PARAM + 0, DIR_REV);
		expectSteps("reverse", r.steps(0, 6), {3, 6, 5, 4, 3, 6});
		r.set(Strata::DIR_PARAM + 0, DIR_PINGPONG);
		// Continues from step 6 heading up, so it bounces straight back.
		expectSteps("ping-pong", r.steps(0, 9), {5, 4, 3, 4, 5, 6, 5, 4, 3});
	}
	{
		// Ping-pong over steps 3-7 with skipped end steps: the step before a
		// skipped end must not play twice at the turn.
		Rig r;
		r.connectIn(Strata::CLK_INPUT + 0, 0.f);
		r.set(Strata::START_PARAM + 0, 2);   // start 3
		r.set(Strata::LENGTH_PARAM + 0, 4);  // steps 3-7
		r.set(Strata::DIR_PARAM + 0, DIR_PINGPONG);
		r.set(Strata::STEP_MODE_PARAM + 6, STEP_SKIP);  // skip 7
		expectSteps("ping-pong, skipped end", r.steps(0, 10), {3, 4, 5, 6, 5, 4, 3, 4, 5, 6});
		r.set(Strata::STEP_MODE_PARAM + 2, STEP_SKIP);  // also skip 3
		expectSteps("ping-pong, both ends skipped", r.steps(0, 6), {5, 4, 5, 6, 5, 4});
	}
	{
		Rig r;
		r.connectIn(Strata::CLK_INPUT + 0, 0.f);
		r.connectIn(Strata::DIR_INPUT + 0, 0.f);  // low = reverse, overrides switch
		expectSteps("dir input low", r.steps(0, 3), {1, 8, 7});
		r.m.inputs[Strata::DIR_INPUT + 0].setVoltage(5.f);
		expectSteps("dir input high", r.steps(0, 3), {8, 1, 2});
	}
	{
		Rig r;
		r.connectIn(Strata::CLK_INPUT + 0, 0.f);
		r.connectIn(Strata::START_INPUT + 0, 2.f * VOLTS_PER_STEP);   // +2 steps
		r.connectIn(Strata::LENGTH_INPUT + 0, -5.f * VOLTS_PER_STEP); // 8 - 5 = 3
		r.connectIn(Strata::RESET_INPUT + 0, 10.f);
		r.run(100);
		expectSteps("start/length CV", r.steps(0, 6), {4, 5, 3, 4, 5, 3});
	}
	{
		Rig r;
		r.connectIn(Strata::CLK_INPUT + 0, 0.f);
		r.set(Strata::LENRANGE_PARAM + 0, 1);  // 9..16
		r.set(Strata::LENGTH_PARAM + 0, 3);    // 12
		expectSteps("length 12", r.steps(0, 13), {1, 2, 3, 4, 5, 6, 7, 8, 1, 2, 3, 4, 1});
	}
	{
		// Reset arriving with a clock plays the start step.
		Rig r;
		r.connectIn(Strata::CLK_INPUT + 0, 0.f);
		r.connectIn(Strata::RESET_INPUT + 0, 0.f);
		r.steps(0, 3);
		r.connectOut(Strata::GATE_OUTPUT + 0);
		r.m.inputs[Strata::RESET_INPUT + 0].setVoltage(10.f);
		r.m.inputs[Strata::CLK_INPUT + 0].setVoltage(10.f);
		r.run(20);
		int s = r.m.ch[0].step;
		bool g = r.m.outputs[Strata::GATE_OUTPUT + 0].getVoltage() > 5.f;
		r.run(220);
		r.m.inputs[Strata::RESET_INPUT + 0].setVoltage(0.f);
		r.m.inputs[Strata::CLK_INPUT + 0].setVoltage(0.f);
		r.run(4560);
		CHECK(s == 0, "reset+clock: step %d, want 1", s + 1);
		CHECK(g, "reset+clock should fire a gate for the start step");
		if (s == 0 && g) std::printf("ok   reset with clock plays start step with gate\n");
		expectSteps("after reset", r.steps(0, 2), {2, 3});
	}
	{
		// Gates: on step fires, muted step does not; 50% of clock period.
		Rig r;
		r.connectIn(Strata::CLK_INPUT + 0, 0.f);
		r.connectOut(Strata::GATE_OUTPUT + 0);
		r.set(Strata::STEP_MODE_PARAM + 2, STEP_MUTE);
		std::vector<int> gates;
		for (int i = 0; i < 4; i++) {
			r.m.inputs[Strata::CLK_INPUT + 0].setVoltage(10.f);
			r.run(10);
			gates.push_back(r.m.outputs[Strata::GATE_OUTPUT + 0].getVoltage() > 5.f);
			r.run(230);
			r.m.inputs[Strata::CLK_INPUT + 0].setVoltage(0.f);
			r.run(4560);
		}
		expectSteps("gates (step 3 muted)", gates, {1, 1, 0, 1});
		// Gate length after a known period of 4800 samples should be ~2400 samples.
		r.m.inputs[Strata::CLK_INPUT + 0].setVoltage(10.f);
		r.run(240);
		r.m.inputs[Strata::CLK_INPUT + 0].setVoltage(0.f);
		r.run(2100);
		CHECK(r.m.outputs[Strata::GATE_OUTPUT + 0].getVoltage() > 5.f, "gate should still be high at 2340 samples");
		r.run(120);
		CHECK(r.m.outputs[Strata::GATE_OUTPUT + 0].getVoltage() < 5.f, "gate should be low at 2460 samples");
	}
	{
		// Divide by 2 and multiply by 3.
		Rig r;
		r.connectIn(Strata::CLK_INPUT + 0, 0.f);
		r.set(Strata::CLKDIV_PARAM + 0, -1.f / 7.f);
		std::vector<int> v = r.steps(0, 6);
		expectSteps("divide by 2", v, {1, 1, 2, 2, 3, 3});
		r.set(Strata::CLKDIV_PARAM + 0, 2.f / 7.f);
		r.steps(0, 2);  // settle
		int before = r.m.ch[0].pos;
		r.steps(0, 4);
		int moved = (r.m.ch[0].pos - before + 8) % 8;
		CHECK(moved == (4 * 3) % 8, "multiply by 3: moved %d positions in 4 clocks, want %d", moved, (4 * 3) % 8);
		if (moved == 4) std::printf("ok   multiply by 3: 12 steps in 4 clocks\n");
		// DIV CV: -5 V = full divide (/8)
		r.set(Strata::CLKDIV_PARAM + 0, 0.f);
		r.connectIn(Strata::DIV_INPUT + 0, -5.f);
		before = r.m.ch[0].pos;
		r.steps(0, 16);
		moved = (r.m.ch[0].pos - before + 8) % 8;
		CHECK(moved == 2, "DIV CV -5 V: moved %d in 16 clocks, want 2", moved);
		if (moved == 2) std::printf("ok   DIV CV -5 V divides by 8\n");
	}
	{
		// CV mode internal clock: 2 Hz at noon with 5 V normal. In 10 s it ticks 20 times;
		// the first tick plays the start step, so the position moves 19 times.
		Rig r;
		r.set(Strata::CLKMODE_PARAM + 0, CLOCK_CV);
		r.run((int) (SR * 10) - 10);
		int ticks = r.m.ch[0].pos;  // pos counts ticks mod 8
		CHECK(ticks == 19 % 8, "CV clock 2 Hz: pos %d after 10 s, want %d", ticks, 19 % 8);
		if (ticks == 19 % 8) std::printf("ok   CV mode clock runs at 2 Hz\n");
		r.connectIn(Strata::CLK_INPUT + 0, 0.f);
		int p = r.m.ch[0].pos;
		r.run((int) SR * 3);
		CHECK(r.m.ch[0].pos == p, "CV clock at 0 V should stop");
		if (r.m.ch[0].pos == p) std::printf("ok   CV mode clock stops at 0 V\n");
	}
	{
		// Clock and reset normalling to channels 2 and 3.
		Rig r;
		r.connectIn(Strata::CLK_INPUT + 0, 0.f);
		r.steps(0, 3);
		CHECK(r.m.ch[1].step == 2 && r.m.ch[2].step == 2, "normalled clock: ch2 %d ch3 %d, want 3", r.m.ch[1].step + 1, r.m.ch[2].step + 1);
		r.connectIn(Strata::RESET_INPUT + 0, 10.f);
		r.run(20);
		CHECK(r.m.ch[1].step == 0 && r.m.ch[2].step == 0, "normalled reset");
		if (!failures) std::printf("ok   clock and reset normalled to ch 2 and 3\n");
	}
	{
		// CV output mixing and scaling.
		Rig r;
		r.set(Strata::STEP_PARAM + 0, 0.5f);  // 2.5 V in 0-5 V range
		r.set(Strata::OUT_PARAM + 1, 0.5f);
		r.connectOut(Strata::CV_OUTPUT + 1);
		r.connectOut(Strata::CV_OUTPUT + 2);
		r.run(10);
		float o1 = r.m.outputs[Strata::CV_OUTPUT + 1].getVoltage();
		float o2 = r.m.outputs[Strata::CV_OUTPUT + 2].getVoltage();
		CHECK(std::fabs(o1 - 3.75f) < 1e-4f, "ch2 out = ch1 2.5 + ch2 1.25: got %f", o1);
		CHECK(std::fabs(o2 - 2.5f) < 1e-4f, "ch3 out alone: got %f", o2);
		r.connectIn(Strata::SCALE_INPUT + 2, 5.f);
		r.run(10);
		o2 = r.m.outputs[Strata::CV_OUTPUT + 2].getVoltage();
		CHECK(std::fabs(o2 - 1.25f) < 1e-4f, "scale 5 V halves: got %f", o2);
		r.m.voltageRange = RANGE_BIPOLAR_5;
		r.run(10);
		o2 = r.m.outputs[Strata::CV_OUTPUT + 2].getVoltage();
		CHECK(std::fabs(o2) < 1e-4f, "bipolar mid = 0 V: got %f", o2);
		std::printf("ok   CV mixing, OUT level, SCALE, range checked\n");
	}
	{
		// Random stays in range, avoids skipped steps, never repeats.
		Rig r;
		r.connectIn(Strata::CLK_INPUT + 0, 0.f);
		r.connectIn(Strata::RND_INPUT + 0, 10.f);
		r.set(Strata::START_PARAM + 0, 4);   // 5
		r.set(Strata::LENGTH_PARAM + 0, 4);  // 5 steps: 5 6 7 8 1
		r.set(Strata::STEP_MODE_PARAM + 6, STEP_SKIP);  // skip 7
		std::vector<int> v = r.steps(0, 200);
		bool ok = true;
		int counts[9] = {};
		for (size_t i = 0; i < v.size(); i++) {
			int s = v[i];
			counts[s]++;
			if (!(s == 5 || s == 6 || s == 8 || s == 1)) ok = false;
			if (i > 0 && v[i] == v[i - 1]) ok = false;
		}
		CHECK(ok, "random out of range or repeated: %s", str(v).c_str());
		CHECK(counts[5] && counts[6] && counts[8] && counts[1], "random should visit every playable step");
		if (ok) std::printf("ok   random: counts 5:%d 6:%d 8:%d 1:%d\n", counts[5], counts[6], counts[8], counts[1]);
	}
	{
		// All steps skipped: no gate, no crash.
		Rig r;
		r.connectIn(Strata::CLK_INPUT + 0, 0.f);
		r.connectOut(Strata::GATE_OUTPUT + 0);
		for (int i = 0; i < 8; i++) r.set(Strata::STEP_MODE_PARAM + i, STEP_SKIP);
		r.set(Strata::DIR_PARAM + 0, DIR_PINGPONG);
		r.m.inputs[Strata::CLK_INPUT + 0].setVoltage(10.f);
		r.run(20);
		CHECK(r.m.outputs[Strata::GATE_OUTPUT + 0].getVoltage() < 5.f, "all skipped: gate should stay low");
		std::printf("ok   all steps skipped\n");
	}

	std::printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
