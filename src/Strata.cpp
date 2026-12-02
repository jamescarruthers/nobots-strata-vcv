// Nobots Strata: eight stored voltages read by three independent sequencer channels.

#include "plugin.hpp"
#include "layout.hpp"

static const int NUM_STEPS = 8;
static const int NUM_CH = 3;

enum StepMode { STEP_MUTE = 0, STEP_SKIP = 1, STEP_ON = 2 };
enum DirMode { DIR_FWD = 0, DIR_PINGPONG = 1, DIR_REV = 2 };
enum ClockMode { CLOCK_GATE = 0, CLOCK_CV = 1 };
enum VoltageRange { RANGE_0_5 = 0, RANGE_0_10 = 1, RANGE_BIPOLAR_5 = 2, NUM_RANGES };

// Each step of the START and LENGTH inputs is 5 V / 8.
static const float VOLTS_PER_STEP = 5.f / 8.f;
// Clock divide/multiply knob covers /8 .. x8 in 15 positions.
static const int CLOCK_RATIO_SPAN = 7;
// Internal clock (CV mode): 2 Hz at noon, +/- 3 octaves across the knob.
static const float CV_CLOCK_BASE_HZ = 2.f;
static const float CV_CLOCK_OCTAVES = 3.f;
// Clocks within this time after a reset do not advance the sequence.
static const float RESET_HOLDOFF = 1e-3f;
// Gate length when the step period is not yet known.
static const float DEFAULT_GATE = 10e-3f;
// Clock edges further apart than this reset the period measurement.
static const float MAX_CLOCK_PERIOD = 20.f;

struct Strata;

struct StepQuantity : ParamQuantity {
	float getDisplayValue() override;
	void setDisplayValue(float v) override;
};

struct LengthQuantity : ParamQuantity {
	int channel = 0;
	float getDisplayValue() override;
	void setDisplayValue(float v) override;
};

struct ClockQuantity : ParamQuantity {
	int channel = 0;
	std::string getDisplayValueString() override;
	std::string getUnit() override {
		return "";
	}
};

struct Strata : Module {
	enum ParamId {
		ENUMS(STEP_PARAM, NUM_STEPS),
		ENUMS(STEP_MODE_PARAM, NUM_STEPS),
		ENUMS(START_PARAM, NUM_CH),
		ENUMS(LENGTH_PARAM, NUM_CH),
		ENUMS(CLKDIV_PARAM, NUM_CH),
		ENUMS(RND_PARAM, NUM_CH),
		ENUMS(DIR_PARAM, NUM_CH),
		ENUMS(OUT_PARAM, NUM_CH),
		// No panel control; set from the context menu.
		ENUMS(CLKMODE_PARAM, NUM_CH),
		ENUMS(LENRANGE_PARAM, NUM_CH),
		PARAMS_LEN
	};
	enum InputId {
		ENUMS(CLK_INPUT, NUM_CH),
		ENUMS(START_INPUT, NUM_CH),
		ENUMS(LENGTH_INPUT, NUM_CH),
		ENUMS(SCALE_INPUT, NUM_CH),
		ENUMS(RESET_INPUT, NUM_CH),
		ENUMS(DIR_INPUT, NUM_CH),
		ENUMS(RND_INPUT, NUM_CH),
		ENUMS(DIV_INPUT, NUM_CH),
		INPUTS_LEN
	};
	enum OutputId {
		ENUMS(CV_OUTPUT, NUM_CH),
		ENUMS(GATE_OUTPUT, NUM_CH),
		OUTPUTS_LEN
	};
	enum LightId {
		ENUMS(STEP_LIGHT, NUM_STEPS * 3),
		ENUMS(GATE_LIGHT, NUM_CH),
		LIGHTS_LEN
	};

	struct Channel {
		// Sequence state
		int pos = 0;       // position within the sequence, 0 .. length-1
		int pingDir = 1;   // ping-pong travel direction
		int step = 0;      // step currently read, 0..7
		bool playable = true;  // false when every step in range is skipped

		// Clock state
		dsp::SchmittTrigger clockTrigger;
		dsp::SchmittTrigger resetTrigger;
		dsp::SchmittTrigger dirTrigger;
		dsp::SchmittTrigger rndTrigger;
		bool baseHigh = false;   // undivided clock level, normalled to the next channel
		bool lastBaseHigh = false;
		bool hadEdge = false;
		float timeSinceEdge = 0.f;
		float period = 0.f;      // measured input clock period, 0 if unknown
		int divCounter = 0;
		int multCount = 0;       // ticks issued since the last input edge
		float phase = 0.f;       // internal clock phase (CV mode)

		float stepPeriod = 0.f;
		float gateTime = 0.f;
		float resetHold = RESET_HOLDOFF;  // the first clock plays the start step
		bool gate = false;
		float cv = 0.f;
	};

	Channel ch[NUM_CH];
	int voltageRange = RANGE_0_5;
	dsp::ClockDivider lightDivider;

	Strata() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);

		for (int i = 0; i < NUM_STEPS; i++) {
			configParam<StepQuantity>(STEP_PARAM + i, 0.f, 1.f, 0.f, string::f("Step %d", i + 1), " V");
			configSwitch(STEP_MODE_PARAM + i, 0.f, 2.f, STEP_ON, string::f("Step %d mode", i + 1),
				{"Mute", "Skip", "On"});
			configLight(STEP_LIGHT + i * 3, string::f("Step %d (R = ch 1, G = ch 2, B = ch 3)", i + 1));
		}

		for (int c = 0; c < NUM_CH; c++) {
			std::string n = string::f("Ch %d ", c + 1);

			configParam(START_PARAM + c, 0.f, 7.f, 0.f, n + "start step", "", 0.f, 1.f, 1.f);
			getParamQuantity(START_PARAM + c)->snapEnabled = true;

			LengthQuantity* lq = configParam<LengthQuantity>(LENGTH_PARAM + c, 0.f, 7.f, 7.f, n + "length", " steps");
			lq->channel = c;
			lq->snapEnabled = true;

			ClockQuantity* cq = configParam<ClockQuantity>(CLKDIV_PARAM + c, -1.f, 1.f, 0.f, n + "clock divide/multiply");
			cq->channel = c;
			cq->randomizeEnabled = false;

			configSwitch(RND_PARAM + c, 0.f, 1.f, 0.f, n + "random", {"Off", "On"});
			configSwitch(DIR_PARAM + c, 0.f, 2.f, DIR_FWD, n + "direction", {"Forward", "Ping-pong", "Reverse"});
			configParam(OUT_PARAM + c, 0.f, 1.f, 1.f, n + "CV output level", "%", 0.f, 100.f);
			getParamQuantity(OUT_PARAM + c)->randomizeEnabled = false;

			configSwitch(CLKMODE_PARAM + c, 0.f, 1.f, CLOCK_GATE, n + "clock input mode", {"Gate", "CV"});
			getParamQuantity(CLKMODE_PARAM + c)->randomizeEnabled = false;
			configSwitch(LENRANGE_PARAM + c, 0.f, 1.f, 0.f, n + "length range", {"1-8 steps", "9-16 steps"});
			getParamQuantity(LENRANGE_PARAM + c)->randomizeEnabled = false;

			std::string clkDesc = (c == 0) ? "" : string::f(" (normalled to ch %d clock)", c);
			std::string rstDesc = (c == 0) ? "" : string::f(" (normalled to ch %d reset)", c);
			configInput(CLK_INPUT + c, n + "clock" + clkDesc);
			configInput(START_INPUT + c, n + "start position CV");
			configInput(LENGTH_INPUT + c, n + "length CV");
			configInput(SCALE_INPUT + c, n + "CV output scale (0-10 V)");
			configInput(RESET_INPUT + c, n + "reset" + rstDesc);
			configInput(DIR_INPUT + c, n + "direction (high = forward, low = reverse)");
			configInput(RND_INPUT + c, n + "random gate");
			configInput(DIV_INPUT + c, n + "clock divide/multiply CV");

			std::string mixDesc = (c == NUM_CH - 1) ? "" : string::f(" (mixed into ch %d when unpatched)", c + 2);
			configOutput(CV_OUTPUT + c, n + "CV" + mixDesc);
			configOutput(GATE_OUTPUT + c, n + "gate" + mixDesc);
			configLight(GATE_LIGHT + c, n + "gate");
		}

		lightDivider.setDivision(32);
		resetChannels();
	}

	void resetChannels() {
		for (int c = 0; c < NUM_CH; c++) {
			ch[c] = Channel();
			ch[c].step = (int) std::round(params[START_PARAM + c].getValue());
		}
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		voltageRange = RANGE_0_5;
		resetChannels();
	}

	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "voltageRange", json_integer(voltageRange));
		return root;
	}

	void dataFromJson(json_t* root) override {
		json_t* j = json_object_get(root, "voltageRange");
		if (j)
			voltageRange = clamp((int) json_integer_value(j), 0, NUM_RANGES - 1);
	}

	// ---- Helpers used by the param quantities ----

	void rangeBounds(float* lo, float* hi) const {
		switch (voltageRange) {
			case RANGE_0_10: *lo = 0.f; *hi = 10.f; break;
			case RANGE_BIPOLAR_5: *lo = -5.f; *hi = 5.f; break;
			default: *lo = 0.f; *hi = 5.f; break;
		}
	}

	float stepVoltage(float v) const {
		float lo, hi;
		rangeBounds(&lo, &hi);
		return lo + v * (hi - lo);
	}

	float stepValueFromVoltage(float volts) const {
		float lo, hi;
		rangeBounds(&lo, &hi);
		return clamp((volts - lo) / (hi - lo), 0.f, 1.f);
	}

	bool longRange(int c) {
		return params[LENRANGE_PARAM + c].getValue() > 0.5f;
	}

	bool cvClockMode(int c) {
		return params[CLKMODE_PARAM + c].getValue() > 0.5f;
	}

	float clockControl(int c) {
		return clamp(params[CLKDIV_PARAM + c].getValue() + inputs[DIV_INPUT + c].getVoltage() / 5.f, -1.f, 1.f);
	}

	static float cvClockRate(float control, float cv) {
		return CV_CLOCK_BASE_HZ * std::pow(2.f, control * CV_CLOCK_OCTAVES) * clamp(cv, 0.f, 10.f) / 5.f;
	}

	// ---- Sequencing ----

	int stepMode(int step) {
		return (int) std::round(params[STEP_MODE_PARAM + step].getValue());
	}

	bool skipped(int start, int pos) {
		return stepMode((start + pos) % NUM_STEPS) == STEP_SKIP;
	}

	/** Moves to the first playable position at or after 0. */
	void resetPosition(int c, int start, int len) {
		Channel& h = ch[c];
		h.pos = 0;
		h.pingDir = 1;
		h.playable = false;
		for (int i = 0; i < len; i++) {
			if (!skipped(start, i)) {
				h.pos = i;
				h.playable = true;
				break;
			}
		}
	}

	void advance(int c, int start, int len, int dir, bool random) {
		Channel& h = ch[c];
		h.playable = false;
		for (int i = 0; i < len; i++) {
			if (!skipped(start, i)) {
				h.playable = true;
				break;
			}
		}
		if (!h.playable)
			return;

		if (random) {
			int choices[16];
			int n = 0;
			for (int i = 0; i < len; i++) {
				if (i != h.pos && !skipped(start, i))
					choices[n++] = i;
			}
			if (n > 0)
				h.pos = choices[random::u32() % n];
			return;
		}

		if (dir == DIR_FWD || dir == DIR_REV) {
			int d = (dir == DIR_FWD) ? 1 : -1;
			for (int i = 0; i < len; i++) {
				h.pos = (h.pos + d + len) % len;
				if (!skipped(start, h.pos))
					break;
			}
			return;
		}

		// Ping-pong: bounce between the first and last playable positions without
		// repeating the end steps. Bouncing over the playable list, not the raw
		// range, stops a skipped end step from repeating its neighbour.
		int play[16];
		int n = 0;
		for (int i = 0; i < len; i++) {
			if (!skipped(start, i))
				play[n++] = i;
		}
		if (n == 1) {
			h.pos = play[0];
			return;
		}
		int idx = -1;
		for (int k = 0; k < n; k++) {
			if (play[k] == h.pos)
				idx = k;
		}
		if (idx < 0) {
			// The current step became skipped: go to the nearest playable step
			// in the direction of travel, turning round at the end.
			if (h.pingDir > 0) {
				for (int k = 0; k < n; k++) {
					if (play[k] > h.pos) {
						h.pos = play[k];
						return;
					}
				}
				h.pingDir = -1;
				h.pos = play[n - 1];
			}
			else {
				for (int k = n - 1; k >= 0; k--) {
					if (play[k] < h.pos) {
						h.pos = play[k];
						return;
					}
				}
				h.pingDir = 1;
				h.pos = play[0];
			}
			return;
		}
		int next = idx + h.pingDir;
		if (next < 0 || next >= n) {
			h.pingDir = -h.pingDir;
			next = idx + h.pingDir;
		}
		h.pos = play[next];
	}

	void process(const ProcessArgs& args) override {
		const float dt = args.sampleTime;
		float resetV = 0.f;     // normalled reset voltage from the previous channel
		bool prevBase = false;  // normalled clock level from the previous channel

		for (int c = 0; c < NUM_CH; c++) {
			Channel& h = ch[c];

			// Start and length
			int start = (int) std::round(params[START_PARAM + c].getValue());
			start += (int) std::floor(inputs[START_INPUT + c].getVoltage() / VOLTS_PER_STEP + 1e-4f);
			start = clamp(start, 0, NUM_STEPS - 1);

			int lenIdx = (int) std::round(params[LENGTH_PARAM + c].getValue());
			lenIdx += (int) std::floor(inputs[LENGTH_INPUT + c].getVoltage() / VOLTS_PER_STEP + 1e-4f);
			lenIdx = clamp(lenIdx, 0, NUM_STEPS - 1);
			int len = lenIdx + 1 + (longRange(c) ? NUM_STEPS : 0);
			if (h.pos >= len)
				h.pos %= len;

			// Direction and random
			int dir = (int) std::round(params[DIR_PARAM + c].getValue());
			if (inputs[DIR_INPUT + c].isConnected()) {
				h.dirTrigger.process(inputs[DIR_INPUT + c].getVoltage(), 0.1f, 1.f);
				dir = h.dirTrigger.isHigh() ? DIR_FWD : DIR_REV;
			}
			bool random = params[RND_PARAM + c].getValue() > 0.5f;
			if (inputs[RND_INPUT + c].isConnected()) {
				h.rndTrigger.process(inputs[RND_INPUT + c].getVoltage(), 0.1f, 1.f);
				random = random || h.rndTrigger.isHigh();
			}

			// Reset, normalled down from the previous channel
			if (inputs[RESET_INPUT + c].isConnected())
				resetV = inputs[RESET_INPUT + c].getVoltage();
			bool doReset = h.resetTrigger.process(resetV, 0.1f, 1.f);

			// Clock
			float control = clockControl(c);
			bool tick = false;
			if (!cvClockMode(c)) {
				bool high;
				if (inputs[CLK_INPUT + c].isConnected()) {
					h.clockTrigger.process(inputs[CLK_INPUT + c].getVoltage(), 0.1f, 1.f);
					high = h.clockTrigger.isHigh();
				}
				else {
					high = prevBase;
				}
				h.baseHigh = high;
				bool edge = high && !h.lastBaseHigh;
				h.lastBaseHigh = high;

				int ratio = (int) std::round(control * CLOCK_RATIO_SPAN);
				int div = (ratio < 0) ? 1 - ratio : 1;
				int mult = (ratio > 0) ? 1 + ratio : 1;

				if (doReset) {
					h.divCounter = 0;
					h.multCount = mult;
				}

				h.timeSinceEdge += dt;
				if (edge) {
					if (h.hadEdge && h.timeSinceEdge < MAX_CLOCK_PERIOD)
						h.period = h.timeSinceEdge;
					else
						h.period = 0.f;
					h.hadEdge = true;
					h.timeSinceEdge = 0.f;

					if (h.divCounter >= div)
						h.divCounter = 0;
					if (h.divCounter == 0)
						tick = true;
					h.divCounter = (h.divCounter + 1) % div;
					h.multCount = 1;
				}
				else if (mult > 1 && h.period > 0.f && h.multCount < mult
					&& h.timeSinceEdge >= h.period * h.multCount / mult) {
					tick = true;
					h.multCount++;
				}
				h.stepPeriod = h.period * div / mult;
			}
			else {
				float cv = inputs[CLK_INPUT + c].isConnected() ? inputs[CLK_INPUT + c].getVoltage() : 5.f;
				float rate = cvClockRate(control, cv);
				if (doReset) {
					h.phase = 0.f;
					h.lastBaseHigh = false;
				}
				else {
					h.phase += rate * dt;
					h.phase -= std::floor(h.phase);
				}
				bool high = h.phase < 0.5f && rate > 0.f;
				tick = high && !h.lastBaseHigh;
				h.lastBaseHigh = high;
				h.baseHigh = high;
				h.stepPeriod = (rate > 0.f) ? 1.f / rate : 0.f;
			}
			prevBase = h.baseHigh;

			if (doReset) {
				resetPosition(c, start, len);
				h.resetHold = RESET_HOLDOFF;
			}

			if (tick) {
				// A clock that arrives with a reset plays the start step instead of advancing.
				if (h.resetHold <= 0.f)
					advance(c, start, len, dir, random);
				h.step = (start + h.pos) % NUM_STEPS;
				if (h.playable && stepMode(h.step) == STEP_ON)
					h.gateTime = (h.stepPeriod > 0.f) ? 0.5f * h.stepPeriod : DEFAULT_GATE;
				else
					h.gateTime = 0.f;
			}
			h.step = (start + h.pos) % NUM_STEPS;

			if (h.resetHold > 0.f)
				h.resetHold -= dt;
			h.gate = h.gateTime > 0.f;
			if (h.gateTime > 0.f)
				h.gateTime -= dt;

			// CV with output level and SCALE input
			float scale = inputs[SCALE_INPUT + c].isConnected()
				? clamp(inputs[SCALE_INPUT + c].getVoltage() / 10.f, 0.f, 1.f)
				: 1.f;
			h.cv = stepVoltage(params[STEP_PARAM + h.step].getValue()) * params[OUT_PARAM + c].getValue() * scale;
		}

		// Outputs: an unpatched output is mixed into the next channel's output.
		float mixCv = 0.f;
		bool mixGate = false;
		for (int c = 0; c < NUM_CH; c++) {
			mixCv += ch[c].cv;
			mixGate = mixGate || ch[c].gate;
			outputs[CV_OUTPUT + c].setVoltage(mixCv);
			outputs[GATE_OUTPUT + c].setVoltage(mixGate ? 10.f : 0.f);
			if (outputs[CV_OUTPUT + c].isConnected())
				mixCv = 0.f;
			if (outputs[GATE_OUTPUT + c].isConnected())
				mixGate = false;
		}

		if (lightDivider.process()) {
			float ldt = args.sampleTime * lightDivider.getDivision();
			for (int i = 0; i < NUM_STEPS; i++) {
				for (int c = 0; c < NUM_CH; c++)
					lights[STEP_LIGHT + i * 3 + c].setBrightness(ch[c].step == i ? 1.f : 0.f);
			}
			for (int c = 0; c < NUM_CH; c++)
				lights[GATE_LIGHT + c].setBrightnessSmooth(ch[c].gate ? 1.f : 0.f, ldt);
		}
	}
};

// ---- Param quantities ----

float StepQuantity::getDisplayValue() {
	Strata* m = dynamic_cast<Strata*>(module);
	if (!m)
		return ParamQuantity::getDisplayValue();
	return m->stepVoltage(getValue());
}

void StepQuantity::setDisplayValue(float v) {
	Strata* m = dynamic_cast<Strata*>(module);
	if (!m) {
		ParamQuantity::setDisplayValue(v);
		return;
	}
	setValue(m->stepValueFromVoltage(v));
}

float LengthQuantity::getDisplayValue() {
	Strata* m = dynamic_cast<Strata*>(module);
	float offset = (m && m->longRange(channel)) ? 9.f : 1.f;
	return std::round(getValue()) + offset;
}

void LengthQuantity::setDisplayValue(float v) {
	Strata* m = dynamic_cast<Strata*>(module);
	float offset = (m && m->longRange(channel)) ? 9.f : 1.f;
	setValue(clamp(std::round(v) - offset, 0.f, 7.f));
}

std::string ClockQuantity::getDisplayValueString() {
	Strata* m = dynamic_cast<Strata*>(module);
	if (m && m->cvClockMode(channel)) {
		float hz = Strata::cvClockRate(getValue(), 5.f);
		return string::f("%.3g Hz at 5 V (%.0f BPM)", hz, hz * 60.f);
	}
	int ratio = (int) std::round(getValue() * CLOCK_RATIO_SPAN);
	if (ratio < 0)
		return string::f("÷%d", 1 - ratio);
	return string::f("×%d", 1 + ratio);
}

// ---- Widgets ----

struct StrataKnob : app::SvgKnob {
	widget::SvgWidget* bg;

	StrataKnob() {
		minAngle = -0.75f * M_PI;
		maxAngle = 0.75f * M_PI;
		shadow->opacity = 0.f;
		bg = new widget::SvgWidget;
		fb->addChildBelow(bg, tw);
		setSvg(Svg::load(asset::plugin(pluginInstance, "res/components/Knob.svg")));
		bg->setSvg(Svg::load(asset::plugin(pluginInstance, "res/components/Knob_bg.svg")));
	}
};

struct StrataTrimmer : app::SvgKnob {
	widget::SvgWidget* bg;

	StrataTrimmer() {
		minAngle = -0.75f * M_PI;
		maxAngle = 0.75f * M_PI;
		shadow->opacity = 0.f;
		bg = new widget::SvgWidget;
		fb->addChildBelow(bg, tw);
		setSvg(Svg::load(asset::plugin(pluginInstance, "res/components/Trimmer.svg")));
		bg->setSvg(Svg::load(asset::plugin(pluginInstance, "res/components/Trimmer_bg.svg")));
	}
};

static const char* const CHANNEL_COLOR_NAMES[NUM_CH] = {"Red", "Green", "Blue"};

static std::shared_ptr<window::Svg> toggleSvg(const std::string& name) {
	return Svg::load(asset::plugin(pluginInstance, "res/components/" + name + ".svg"));
}

/** Two-way coloured toggle: down = off, up = on. */
template <int C>
struct RandomToggle : app::SvgSwitch {
	RandomToggle() {
		shadow->opacity = 0.f;
		std::string n = std::string("Toggle") + CHANNEL_COLOR_NAMES[C];
		addFrame(toggleSvg(n + "_down"));
		addFrame(toggleSvg(n + "_up"));
	}
};

/** Three-way coloured toggle: up = forward, middle = ping-pong, down = reverse. */
template <int C>
struct DirectionToggle : app::SvgSwitch {
	DirectionToggle() {
		shadow->opacity = 0.f;
		std::string n = std::string("Toggle") + CHANNEL_COLOR_NAMES[C];
		addFrame(toggleSvg(n + "_up"));
		addFrame(toggleSvg(n + "_mid"));
		addFrame(toggleSvg(n + "_down"));
	}
};

/** Horizontal three-way toggle: left = mute, middle = skip, right = on. */
struct StepToggle : app::SvgSwitch {
	StepToggle() {
		shadow->opacity = 0.f;
		addFrame(toggleSvg("ToggleH_left"));
		addFrame(toggleSvg("ToggleH_mid"));
		addFrame(toggleSvg("ToggleH_right"));
	}
};

struct StepSlider : app::SvgSlider {
	StepSlider() {
		horizontal = true;
		setBackgroundSvg(Svg::load(asset::plugin(pluginInstance, "res/components/Slider_bg.svg")));
		setHandleSvg(Svg::load(asset::plugin(pluginInstance, "res/components/Slider_handle.svg")));
		setHandlePos(
			mm2px(Vec(layout::SLIDER_HANDLE_MIN_X, layout::SLIDER_HANDLE_Y)),
			mm2px(Vec(layout::SLIDER_HANDLE_MAX_X, layout::SLIDER_HANDLE_Y)));
	}
};

template <template <int> class T>
static app::ParamWidget* createChannelParam(int c, Vec pos, Module* module, int paramId) {
	switch (c) {
		case 0: return createParamCentered<T<0>>(pos, module, paramId);
		case 1: return createParamCentered<T<1>>(pos, module, paramId);
		default: return createParamCentered<T<2>>(pos, module, paramId);
	}
}

struct StrataWidget : ModuleWidget {
	StrataWidget(Strata* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/Strata.svg")));

		for (int i = 0; i < NUM_STEPS; i++) {
			float y = layout::STEP_ROW_Y[i];
			addParam(createParamCentered<StepToggle>(mm2px(Vec(layout::STEP_SWITCH_X, y)), module, Strata::STEP_MODE_PARAM + i));
			addParam(createParamCentered<StepSlider>(mm2px(Vec(layout::STEP_SLIDER_X, y)), module, Strata::STEP_PARAM + i));
			addChild(createLightCentered<MediumLight<RedGreenBlueLight>>(mm2px(Vec(layout::STEP_LED_X, y)), module, Strata::STEP_LIGHT + i * 3));
		}

		for (int c = 0; c < NUM_CH; c++) {
			addParam(createParamCentered<StrataKnob>(mm2px(layout::START_KNOB[c]), module, Strata::START_PARAM + c));
			addParam(createParamCentered<StrataKnob>(mm2px(layout::LENGTH_KNOB[c]), module, Strata::LENGTH_PARAM + c));
			addParam(createParamCentered<StrataKnob>(mm2px(layout::CLKDIV_KNOB[c]), module, Strata::CLKDIV_PARAM + c));
			addParam(createParamCentered<StrataTrimmer>(mm2px(layout::OUT_TRIM[c]), module, Strata::OUT_PARAM + c));
			addParam(createChannelParam<RandomToggle>(c, mm2px(layout::RND_SWITCH[c]), module, Strata::RND_PARAM + c));
			addParam(createChannelParam<DirectionToggle>(c, mm2px(layout::DIR_SWITCH[c]), module, Strata::DIR_PARAM + c));

			float dy = layout::CH_DY[c];
			auto jack = [&](int col, int row) {
				return mm2px(Vec(layout::JACK_X[col], layout::JACK_Y[row] + dy));
			};
			addInput(createInputCentered<PJ301MPort>(jack(0, 0), module, Strata::CLK_INPUT + c));
			addInput(createInputCentered<PJ301MPort>(jack(1, 0), module, Strata::START_INPUT + c));
			addInput(createInputCentered<PJ301MPort>(jack(2, 0), module, Strata::LENGTH_INPUT + c));
			addInput(createInputCentered<PJ301MPort>(jack(3, 0), module, Strata::SCALE_INPUT + c));
			addOutput(createOutputCentered<PJ301MPort>(jack(4, 0), module, Strata::CV_OUTPUT + c));
			addInput(createInputCentered<PJ301MPort>(jack(0, 1), module, Strata::RESET_INPUT + c));
			addInput(createInputCentered<PJ301MPort>(jack(1, 1), module, Strata::DIR_INPUT + c));
			addInput(createInputCentered<PJ301MPort>(jack(2, 1), module, Strata::RND_INPUT + c));
			addInput(createInputCentered<PJ301MPort>(jack(3, 1), module, Strata::DIV_INPUT + c));
			addOutput(createOutputCentered<PJ301MPort>(jack(4, 1), module, Strata::GATE_OUTPUT + c));

			Vec led = mm2px(layout::GATE_LED[c]);
			if (c == 0)
				addChild(createLightCentered<MediumLight<RedLight>>(led, module, Strata::GATE_LIGHT + c));
			else if (c == 1)
				addChild(createLightCentered<MediumLight<GreenLight>>(led, module, Strata::GATE_LIGHT + c));
			else
				addChild(createLightCentered<MediumLight<BlueLight>>(led, module, Strata::GATE_LIGHT + c));
		}
	}

	void appendContextMenu(Menu* menu) override {
		Strata* module = getModule<Strata>();
		if (!module)
			return;

		menu->addChild(new MenuSeparator);
		menu->addChild(createIndexPtrSubmenuItem("Step voltage range",
			{"0 V to 5 V", "0 V to 10 V", "-5 V to +5 V"}, &module->voltageRange));

		for (int c = 0; c < NUM_CH; c++) {
			menu->addChild(new MenuSeparator);
			menu->addChild(createMenuLabel(string::f("Channel %d", c + 1)));
			menu->addChild(createIndexSubmenuItem("Clock input",
				{"Gate: knob divides/multiplies", "CV: internal clock"},
				[=]() { return (size_t) module->params[Strata::CLKMODE_PARAM + c].getValue(); },
				[=](size_t i) { module->params[Strata::CLKMODE_PARAM + c].setValue((float) i); }));
			menu->addChild(createIndexSubmenuItem("Length range",
				{"1-8 steps", "9-16 steps"},
				[=]() { return (size_t) module->params[Strata::LENRANGE_PARAM + c].getValue(); },
				[=](size_t i) { module->params[Strata::LENRANGE_PARAM + c].setValue((float) i); }));
		}
	}
};

Model* modelStrata = createModel<Strata, StrataWidget>("Strata");
