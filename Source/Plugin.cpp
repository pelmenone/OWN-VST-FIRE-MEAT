#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include "BinaryData.h"

#include "Params.h"
#include "Presets.h"
static juce::String show (int i, float v)
{
    if (i == ATT || i == DEC || i == REL || i == PTIME || i == GLIDE)
        return v < 1 ? juce::String (juce::roundToInt (v * 1000)) + " ms" : juce::String (v, 2) + " s";
    if (i == CUT || i == RFREQ) return juce::String (juce::roundToInt (v)) + " Hz";
    if (i == WRATE || i == DSPEED) return juce::String (v, 1) + " Hz";
    if (i == SEMI || i == PUN) return juce::String (juce::roundToInt (v)) + " st";
    if (i == DET) return juce::String (juce::roundToInt (v)) + " ct";
    if (i == RES) return juce::String (v, 2);
    if (i == LFORATE) return juce::String (v, 1) + " Hz";
    if (i == BEATSLEW) return juce::String (juce::roundToInt (v)) + " ms";
    if (i == SH1 || i == SH2) return juce::String (v, 1);
    return juce::String (juce::roundToInt (v * 100)) + "%";
}
static const float patterns[10][16] = {
 {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1}, {1,0,1,0,1,0,1,0,1,0,1,0,1,0,1,0}, {1,1,1,1,0,0,0,0,1,1,1,1,0,0,0,0},
 {1,0,1,1,0,1,0,1,1,0,1,1,0,1,0,1}, {.2f,.5f,.8f,1,.2f,.5f,.8f,1,.2f,.5f,.8f,1,.2f,.5f,.8f,1}, {1,.3f,1,.3f,1,.3f,.3f,1,1,.3f,1,.3f,1,1,.3f,1},
 {1,.9f,.8f,.7f,.6f,.5f,.4f,.3f,.2f,.1f,0,0,0,0,0,0}, {1,0,.5f,1,0,0,1,.3f,0,1,0,.6f,1,0,0,.4f},
 {.3f,1,.3f,.6f,.3f,1,.3f,.6f,.3f,1,.3f,.6f,.3f,1,1,.3f}, {.06f,.12f,.18f,.25f,.31f,.37f,.44f,.5f,.56f,.62f,.7f,.75f,.82f,.88f,.94f,1}};
static const char* patNames[10] = { "CUSTOM / LIVE","STUTTER","HALF-TIME","GATE","PUMP","RAGE","TAPE STOP","GLITCH","UNDERGROUND","REVERSE" };

// форма волны: shape 0 синус, 1 треугольник, 2 пила, 3 квадрат; warp гнёт фазу
static float wave (double ph, float shape, float warp)
{
    const float k = .5f - .45f * warp;
    float t = (float) (ph - std::floor (ph));
    t = t < k ? .5f * t / k : .5f + .5f * (t - k) / (1 - k);
    auto one = [t] (int i) {
        const float sn = juce::dsp::FastMathApproximations::sin (juce::MathConstants<float>::twoPi * (t > .5f ? t - 1 : t));
        if (i == 0) return sn;
        if (i == 1) return 1 - 4 * std::abs (std::fmod (t + .25f, 1.0f) - .5f);
        if (i == 2) return 2 * std::fmod (t + .5f, 1.0f) - 1;
        return 13 * sn / (1 + 12 * std::abs (sn));
    };
    const int i = juce::jmin ((int) shape, 2);
    const float f = shape - (float) i;
    return one (i) * (1 - f) + one (i + 1) * f;
}

struct Voice
{
    juce::ADSR env;
    juce::dsp::StateVariableTPTFilter<float> filter;
    double p1 = 0, p2 = 0, lfo = 0, time = 0;
    float note = 60, target = 60, vel = 0;
    int key = -1;
};

class SoftBoom : public juce::AudioProcessor
{
public:
    juce::AudioProcessorValueTreeState state;
    int program = 0, theme = 0;
    juce::String presetName = presets[0].name;
    float scope[2048] = {};
    std::atomic<int> scopePos { 0 };

    SoftBoom() : AudioProcessor (BusesProperties().withOutput ("Out", juce::AudioChannelSet::stereo(), true)),
                 state (*this, nullptr, "P", layout()) { for (int i = 0; i < N; ++i) raw[i] = state.getRawParameterValue (ids[i]); }
    std::atomic<float>* raw[N] = {};

    static juce::AudioProcessorValueTreeState::ParameterLayout layout()
    {
        juce::AudioProcessorValueTreeState::ParameterLayout l;
        for (int i = 0; i < N; ++i)
        {
            juce::NormalisableRange<float> r (lo[i], hi[i]);
            if (i == MODE || i == OSC2 || i == SEMI || i == DTIME || i == EMODE || i == GDIV || i == BEATON || i == BEATDIV || i == FTYPE || i == LFOSH || i == LFODEST || i == PLAY) r.interval = 1;
            if (i == CUT) r.setSkewForCentre (1500);
            l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID (ids[i], 1), names[i], r, defv[i],
                   juce::AudioParameterFloatAttributes().withStringFromValueFunction ([i] (float v, int) { return show (i, v); })));
        }
        return l;
    }
    float get (int i) const { return raw[i]->load(); }
    void set (int i, float v) { auto* q = state.getParameter (ids[i]); q->setValueNotifyingHost (q->convertTo0to1 (v)); }

    void prepareToPlay (double sr, int block) override
    {
        rate = sr;
        for (auto& v : voices)
        {
            v.env.setSampleRate (sr);
            v.filter.prepare ({ sr, (juce::uint32) block, 1 });
            v.env.reset(); v.filter.reset(); v.key = -1;
        }
        held.clear();
        reverb.setSampleRate (sr);
        const juce::dsp::ProcessSpec spec { sr, (juce::uint32) block, 2 };
        chorus.prepare (spec); chorus.setRate (.8f); chorus.setDepth (.4f); chorus.setCentreDelay (7.0f); chorus.setFeedback (.1f);
        phaser.prepare (spec); phaser.setRate (.5f); phaser.setDepth (.7f); phaser.setCentreFrequency (900.0f); phaser.setFeedback (.3f);
        limiter.prepare (spec); limiter.setThreshold (-3.0f); limiter.setRelease (80.0f);
        echo.setSize (2, (int) (sr * 4));
        echo.clear(); echoPos = 0;
    }
    void releaseResources() override {}

    void processBlock (juce::AudioBuffer<float>& buf, juce::MidiBuffer& midi) override
    {
        juce::ScopedNoDenormals noDenormals;
        buf.clear();
        for (int i = 0; i < N; ++i) p[i] = get (i);
        for (auto& v : voices)
        {
            v.env.setParameters ({ p[ATT], p[DEC], p[SUS], p[REL] });
            v.filter.setResonance (p[RES]);
            v.filter.setType (p[FTYPE] < .5f ? juce::dsp::StateVariableTPTFilterType::lowpass
                            : p[FTYPE] < 1.5f ? juce::dsp::StateVariableTPTFilterType::highpass
                                              : juce::dsp::StateVariableTPTFilterType::bandpass);
        }

        if (auto* head = getPlayHead())
            if (auto info = head->getPosition())
            {
                if (auto t = info->getBpm()) bpm = juce::jmax (40.0, *t);
                if (auto q = info->getPpqPosition()) beatPos = *q;
            }
        int pos = 0;
        for (const auto m : midi)
        {
            render (buf, pos, m.samplePosition);
            pos = m.samplePosition;
            handle (m.getMessage());
        }
        render (buf, pos, buf.getNumSamples());

        if (auto* head = getPlayHead())
            if (auto info = head->getPosition())
                if (auto t = info->getBpm()) bpm = juce::jmax (40.0, *t);

        if (buf.getNumChannels() > 1)
        {
            static const double beats[] = { 2, 1, .75, .5, .25 };
            const int len = echo.getNumSamples(), m = (int) p[EMODE];
            const int delay = juce::jlimit (1, len - 1, (int) (beats[(int) p[DTIME]] * 60 / bpm * rate));
            auto* L = buf.getWritePointer (0); auto* R = buf.getWritePointer (1);
            auto* eL = echo.getWritePointer (0); auto* eR = echo.getWritePointer (1);
            for (int i = 0; i < buf.getNumSamples(); ++i)
            {
                const int rd = (echoPos - delay + len) % len;
                const float a = eL[rd], b = eR[rd], in = L[i], fb = m == 2 ? 0.0f : p[EFB];
                eL[echoPos] = in + (m == 1 ? b : a) * fb;                 // 1 = пинг-понг
                eR[echoPos] = (m == 1 ? 0.0f : in) + (m == 1 ? a : b) * fb;
                L[i] += a * p[ECHO]; R[i] += b * p[ECHO];
                echoPos = (echoPos + 1) % len;
            }
            juce::Reverb::Parameters rp;
            rp.roomSize = p[RSIZE]; rp.damping = .4f; rp.width = 1;
            rp.wetLevel = p[REV] * .4f; rp.dryLevel = 1 - p[REV] * .3f;
            reverb.setParameters (rp);
            if (p[REV] > 0) reverb.processStereo (L, R, buf.getNumSamples());
        }

        if (buf.getNumChannels() == 2)
        {
            juce::dsp::AudioBlock<float> blk (buf);
            juce::dsp::ProcessContextReplacing<float> ctx (blk);
            if (p[CHORUS] > 0) { chorus.setMix (p[CHORUS] * .5f); chorus.process (ctx); }
            if (p[PHASER] > 0) { phaser.setMix (p[PHASER] * .6f); phaser.process (ctx); }
            limiter.process (ctx);
        }
        int w = scopePos.load();
        for (int s = 0; s < buf.getNumSamples(); ++s) { scope[w] = buf.getSample (0, s); w = (w + 1) & 2047; }
        scopePos = w;
    }

    void handle (const juce::MidiMessage& m)
    {
        const bool bass = p[MODE] < .5f || p[PLAY] > .5f;
        const int key = m.getNoteNumber();
        if (m.isNoteOn())
        {
            Voice* v = &voices[0];
            const bool legato = bass && ! held.isEmpty();
            if (! bass)
            {
                for (auto& c : voices) if (! c.env.isActive()) { v = &c; break; }
                if (v->env.isActive()) v = &voices[next++ % 8];
            }
            held.addIfNotAlreadyThere (key);
            v->key = key; v->target = (float) key; v->vel = m.getFloatVelocity();
            if (! legato || (p[GLIDE] <= 0 && p[PLAY] < 1.5f))
            {
                v->note = (! bass && p[GLIDE] > 0) ? lastNote : (float) key;
                v->time = 0;
                if (bass) { v->p1 = v->p2 = 0; v->env.reset(); v->filter.reset(); }
                v->env.noteOn();
            }
            lastNote = (float) key;
        }
        else if (m.isNoteOff())
        {
            held.removeFirstMatchingValue (key);
            for (auto& v : voices)
                if (v.key == key)
                {
                    if (bass && ! held.isEmpty()) { v.key = held.getLast(); v.target = (float) v.key; }
                    else v.env.noteOff();
                }
        }
        else if (m.isAllNotesOff() || m.isAllSoundOff())
        {
            held.clear();
            for (auto& v : voices) v.env.noteOff();
        }
    }

    void render (juce::AudioBuffer<float>& buf, int from, int to)
    {
        const bool bass = p[MODE] < .5f, two = p[OSC2] > .5f;
        const float glide = p[GLIDE] > 0 ? 1 - std::exp (-1.0f / (p[GLIDE] * .35f * (float) rate)) : 1.0f;
        const float drive = 1 + p[DRV] * 9, norm = 1 / std::tanh (drive);
        const float slew = 1 - std::exp (-1.0f / (p[BEATSLEW] * .001f * (float) rate));
        const double tau = juce::MathConstants<double>::twoPi;
        const double d = std::exp2 (p[DET] / 1200.0), semi = std::exp2 (p[SEMI] / 12.0);
        for (int s = from; s < to; ++s)
        {
            wobPhase += tau * p[WRATE] / rate;
            gatePhase += bpm / 60 * (1 << (int) p[GDIV]) / rate; gatePhase -= std::floor (gatePhase);
            drunkPhase += tau * p[DSPEED] / rate;
            lfoPh += p[LFORATE] / rate; lfoPh -= std::floor (lfoPh);
            const float l = p[LFODEP] > 0 ? wave (lfoPh, p[LFOSH], 0.0f) * p[LFODEP] : 0.0f; const int ld = (int) p[LFODEST];
            const float lfoCut = ld == 0 ? std::exp2 (l * 3) : 1.0f, lfoVol = ld == 2 ? 1 - p[LFODEP] * .5f + l * .5f : 1.0f;
            const double lfoPitch = ld == 1 ? l * 2.0 : 0.0;
            const float lw = ld == 3 ? l * .5f : 0.0f, w1 = juce::jlimit (0.0f, 1.0f, p[WP1] + lw), w2 = juce::jlimit (0.0f, 1.0f, p[WP2] + lw);
            const float cut = juce::jlimit (30.0f, (float) rate * .45f,
                p[CUT] * lfoCut * std::pow (2.0f, p[WOB] * 3 * ((float) std::sin (wobPhase) - .6f)));
            const double drunk = lfoPitch + p[DRUNK] * 4 * (std::sin (drunkPhase) + .5 * std::sin (drunkPhase * 3.3));
            float mix = 0;
            for (auto& v : voices)
            {
                if (! v.env.isActive()) continue;
                const float e = v.env.getNextSample();
                v.note += (v.target - v.note) * glide;
                double n = v.note + drunk + p[PUN] * std::exp (-v.time / p[PTIME])
                         + p[VIB] * .3 * std::sin (v.lfo) * juce::jmin (1.0, v.time * 2);
                const double dt = 440.0 * std::exp2 ((n - 69) / 12) / rate;
                const double dt2 = dt / d * semi;
                float x = p[LVL1] * .5f * (wave (v.p1, p[SH1], w1) + wave (v.p1 + dt * .5, p[SH1], w1));
                if (two) x = .6f * (x + .5f * (wave (v.p2, p[SH2], w2) + wave (v.p2 + dt2 * .5, p[SH2], w2)));
                v.p1 += dt * (two ? d : 1.0); v.p1 -= std::floor (v.p1);
                v.p2 += dt2; v.p2 -= std::floor (v.p2);
                x = std::tanh (x * drive) * norm;
                x += p[NOISE] * (rng.nextFloat() * 2 - 1);
                if (s == from || (s & 15) == 0) v.filter.setCutoffFrequency (juce::jlimit (30.0f, (float) rate * .45f, cut * std::exp2 (p[FENV] * 4 * e)));
                x = v.filter.processSample (0, x);
                mix += x * (bass ? 1.0f : .45f) * e * (.3f + .7f * v.vel);
                v.lfo += tau * 5.2 / rate;
                v.time += 1.0 / rate;
            }
            mix *= lfoVol;
            if (p[FOLD] > 0)  mix = std::sin (mix * (1 + p[FOLD] * 7)) * (1 - p[FOLD] * .3f);
            ringPhase += tau * p[RFREQ] / rate;
            mix *= 1 - p[RING] + p[RING] * (float) std::sin (ringPhase);
            if (p[CRUSH] > 0)
            {
                if (--crushCount <= 0) { crushCount = 1 + (int) (p[CRUSH] * p[CRUSH] * 30); crushHold = std::round (mix * 16) / 16; }
                mix = crushHold;
            }
            if (p[GATE] > 0 && gatePhase > .5) mix *= 1 - p[GATE];
            mix = std::tanh (mix);
            mix = juce::jlimit (-1.0f, 1.0f, mix * (1 + p[CLIP] * 12)) * (1 - p[CLIP] * .25f) * p[VOL] * .5f;
            for (int c = 0; c < buf.getNumChannels(); ++c) buf.setSample (c, s, mix);
        }
    }

    juce::StringArray usedSeeds;
    // новый звук из числа seed; использованные seed хранятся в проекте, повтора не будет
    void randomize (int cat)
    {
        juce::int64 seed;
        do seed = juce::Random::getSystemRandom().nextInt64() & 0xffffffffffLL; while (usedSeeds.contains (juce::String (seed)));
        usedSeeds.add (juce::String (seed));
        juce::Random r (seed);
        auto R = [&] (float a, float b) { return a + (b - a) * r.nextFloat(); };
        auto L = [&] (float a, float b) { return a * std::pow (b / a, r.nextFloat()); };
        auto ch = [&] (float q) { return r.nextFloat() < q; };
        if (cat < 0) cat = r.nextInt (5);
        const bool bass = cat == 0, pl = cat == 2;
        float v[N]; for (int k = 0; k < N; ++k) v[k] = defv[k];
        v[MODE] = bass ? 0.0f : 1.0f; v[VOL] = R (.42f, .52f);
        v[ATT] = bass || pl ? R (.001f, .004f) : L (.005f, 1.2f);  v[DEC] = bass ? R (1, 4) : pl ? R (.1f, .5f) : R (.4f, 3);
        v[SUS] = bass ? R (0, .4f) : pl ? 0.0f : R (.4f, .95f);      v[REL] = bass ? R (.1f, .4f) : pl ? R (.08f, .4f) : L (.2f, 3);
        v[CUT] = bass ? L (1500, 9000) : L (1500, 14000);             v[DRV] = R (0, bass ? .9f : .4f);
        v[PUN] = bass ? R (8, 34) : ch (.3f) ? R (-12, 12) : 0.0f;   v[PTIME] = R (.02f, .2f);
        v[GLIDE] = ch (.4f) ? R (0, .3f) : 0.0f;                      v[SH1] = bass ? R (0, 1.2f) : R (0, 3);
        v[WP1] = ch (.6f) ? R (0, .9f) : 0.0f;                        v[OSC2] = ch (bass ? .3f : .7f) ? 1.0f : 0.0f;
        v[SH2] = R (0, 3); v[WP2] = R (0, .9f);
        const float semis[] = { -12, -7, 0, 5, 7, 12, 19 }; v[SEMI] = semis[r.nextInt (7)];
        v[DET] = bass ? 0.0f : R (0, 30);                             v[VIB] = bass ? 0.0f : R (0, .6f);
        v[FOLD] = ch (.3f) ? R (.1f, .7f) : 0.0f;  v[CRUSH] = ch (.2f) ? R (.1f, .6f) : 0.0f;  v[RING] = ch (.15f) ? R (.1f, .5f) : 0.0f;
        v[WOB] = ch (.25f) ? R (.1f, .7f) : 0.0f;  v[WRATE] = L (.5f, 12);  v[GATE] = ch (.15f) ? R (.2f, .7f) : 0.0f;
        v[ECHO] = ch (.5f) ? R (.1f, .5f) : 0.0f;  v[DTIME] = (float) r.nextInt (5);  v[EMODE] = (float) r.nextInt (3);  v[EFB] = R (.2f, .7f);
        v[REV] = bass || ! ch (.6f) ? 0.0f : R (.1f, .7f);            v[DRUNK] = ch (.2f) ? R (.1f, .7f) : 0.0f;
        v[CLIP] = R (0, bass ? .8f : .3f);                            v[NOISE] = ch (.1f) ? R (.05f, .3f) : 0.0f;
        v[RES] = R (.6f, 2.5f); v[FENV] = ch (.3f) ? R (-.5f, .8f) : 0.0f; v[LFODEP] = ch (.3f) ? R (.1f, .6f) : 0.0f;
        v[LFORATE] = L (.2f, 8); v[LFODEST] = (float) r.nextInt (4); v[LFOSH] = (float) r.nextInt (4); v[CHORUS] = ch (.3f) ? R (.1f, .6f) : 0.0f;
        for (int k = 0; k < N; ++k) if (k < STEP || k >= RES) set (k, v[k]);
        presetName = "RANDOM " + juce::String (usedSeeds.size());
    }

    void savePreset (const juce::File& f)
    {
        if (auto xml = state.copyState().createXml())
            if (xml->writeTo (f)) presetName = f.getFileNameWithoutExtension();
    }
    void loadPreset (const juce::File& f)
    {
        if (auto xml = juce::parseXML (f))
            if (xml->hasTagName (state.state.getType()))
            {
                state.replaceState (juce::ValueTree::fromXml (*xml));
                presetName = f.getFileNameWithoutExtension();
            }
    }

    int getNumPrograms() override { return numPresets; }
    int getCurrentProgram() override { return program; }
    const juce::String getProgramName (int i) override { return presets[i].name; }
    void changeProgramName (int, const juce::String&) override {}
    void setCurrentProgram (int i) override { if (i != program && i >= 0 && i < numPresets) load (i); }
    void load (int i)
    {
        program = i; presetName = presets[i].name;
        for (int k = 0; k < N; ++k) set (k, k < STEP + 16 ? presetValue (i, k) : defv[k]);
    }
    void getStateInformation (juce::MemoryBlock& d) override
    {
        auto t = state.copyState();
        t.setProperty ("program", program, nullptr); t.setProperty ("theme", theme, nullptr);
        t.setProperty ("seeds", usedSeeds.joinIntoString (","), nullptr); t.setProperty ("pname", presetName, nullptr);
        if (auto xml = t.createXml()) copyXmlToBinary (*xml, d);
    }
    void setStateInformation (const void* d, int size) override
    {
        if (auto xml = getXmlFromBinary (d, size))
        {
            auto t = juce::ValueTree::fromXml (*xml);
            program = juce::jlimit (0, numPresets - 1, (int) t.getProperty ("program", 0));
            theme = juce::jlimit (0, 2, (int) t.getProperty ("theme", 0));
            usedSeeds.clear(); usedSeeds.addTokens (t.getProperty ("seeds").toString(), ",", ""); usedSeeds.removeEmptyStrings();
            presetName = t.getProperty ("pname", presets[program].name).toString();
            state.replaceState (t);
        }
    }
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "pelmenone vst"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 5; }

private:
    Voice voices[8];
    juce::Array<int> held;
    juce::Reverb reverb;
    juce::AudioBuffer<float> echo;
    float p[N] = {}, lastNote = 60, crushHold = 0;
    double bpm = 140, rate = 44100, wobPhase = 0, gatePhase = 0, drunkPhase = 0, ringPhase = 0;
    int next = 0, echoPos = 0, crushCount = 0;
    juce::Random rng;
    double beatPos = 0, lfoPh = 0;
    juce::dsp::Chorus<float> chorus; juce::dsp::Phaser<float> phaser; juce::dsp::Limiter<float> limiter;
    float beatGain = 1;
};

static juce::Colour blood (0xffc4000f), arrowc (0xffc4000f), hdrc (0xffe4e0dc);
static const juce::Colour bone (0xffe4e0dc), coal (0xee0b0708);
struct Fonts
{
    juce::Typeface::Ptr main = juce::Typeface::createSystemTypefaceFor (BinaryData::main_ttf, (size_t) BinaryData::main_ttfSize);
    juce::Typeface::Ptr title = juce::Typeface::createSystemTypefaceFor (BinaryData::title_ttf, (size_t) BinaryData::title_ttfSize);
};
static juce::Font txt (float h)   { juce::SharedResourcePointer<Fonts> f; return juce::Font (juce::FontOptions (f->main).withHeight (h)); }
static juce::Font title (float h) { juce::SharedResourcePointer<Fonts> f; return juce::Font (juce::FontOptions (f->title).withHeight (h)); }

struct Knob : juce::Slider, private juce::Timer
{
    float shown = -1, speed = 0;
    void valueChanged() override { startTimerHz (60); }
    void timerCallback() override
    {
        const float target = (float) valueToProportionOfLength (getValue());
        if (shown < 0) shown = target;
        speed = speed * .65f + (target - shown) * .2f;   // пружинка: догоняет и чуть покачивается
        shown += speed;
        if (std::abs (speed) < .0015f && std::abs (target - shown) < .0015f) { shown = target; speed = 0; stopTimer(); }
        repaint();
    }
};

struct Look : juce::LookAndFeel_V4
{
    juce::Image verity = juce::ImageCache::getFromMemory (BinaryData::smile_png, BinaryData::smile_pngSize).rescaled (128, 128, juce::Graphics::highResamplingQuality);
    Look()
    {
        setColour (juce::ComboBox::backgroundColourId, coal);
        setColour (juce::ComboBox::textColourId, bone);
        setColour (juce::ComboBox::outlineColourId, blood);
        setColour (juce::ComboBox::arrowColourId, blood);
        setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff0b0708));
        setColour (juce::PopupMenu::highlightedBackgroundColourId, blood);
        setColour (juce::TextButton::buttonColourId, coal);
        setColour (juce::TextButton::textColourOffId, bone);
    }
    juce::Font getComboBoxFont (juce::ComboBox&) override { return txt (20); }
    juce::Font getPopupMenuFont() override { return txt (18); }
    juce::Font getTextButtonFont (juce::TextButton&, int) override { return txt (17); }
    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider& sl) override
    {
        float bounce = 0;
        if (auto* k = dynamic_cast<Knob*> (&sl))
        {
            if (k->shown < 0) k->shown = pos;
            pos = juce::jlimit (-.04f, 1.04f, k->shown);
            bounce = juce::jmin (.12f, std::abs (k->speed) * 1.6f);
        }
        auto c = juce::Rectangle<int> (x, y, w, h).toFloat().getCentre();
        const float r = juce::jmin (w, h) * .5f - 2, a = a0 + pos * (a1 - a0), s = (r - 6) * 2 * (1 + bounce);
        juce::Path back, arc;
        back.addCentredArc (c.x, c.y, r - 2, r - 2, 0, a0, a1, true);
        arc.addCentredArc (c.x, c.y, r - 2, r - 2, 0, a0, a, true);
        g.setColour (juce::Colour (0xff2b2426)); g.strokePath (back, juce::PathStrokeType (4));
        g.setColour (blood); g.strokePath (arc, juce::PathStrokeType (4));
        const auto turn = juce::AffineTransform::rotation (a, c.x, c.y);
        g.drawImageTransformed (verity, juce::AffineTransform::scale (s / verity.getWidth())
            .translated (c.x - s / 2, c.y - s / 2).followedBy (turn));
        juce::Path arrow;   // стрелка между глаз
        arrow.addArrow ({ c.x, c.y + s * .05f, c.x, c.y - s * .49f }, s * .09f, s * .24f, s * .22f);
        g.setColour (arrowc); g.fillPath (arrow, turn);
    }
};

struct PresetList : juce::ListBoxModel
{
    std::vector<int> items; std::function<void (int)> pick; juce::String* current = nullptr;
    int getNumRows() override { return (int) items.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool sel) override
    {
        if (row >= (int) items.size()) return;
        const int i = items[(size_t) row];
        juce::ignoreUnused (sel);
        if (current != nullptr && *current == presets[i].name) { g.setColour (blood.withAlpha (.8f)); g.fillRect (0, 0, w, h); }
        g.setColour (current != nullptr && *current == presets[i].name ? hdrc : bone); g.setFont (txt (19));
        g.drawText (presets[i].name, 12, 0, w - 90, h, juce::Justification::centredLeft);
        g.setColour (bone.withAlpha (.5f)); g.drawText (catNames[presets[i].cat], w - 80, 0, 70, h, juce::Justification::centredRight);
    }
    void listBoxItemClicked (int row, const juce::MouseEvent&) override { if (row < (int) items.size() && pick) pick (items[(size_t) row]); }
};

struct Game : juce::Component, private juce::Timer
{
    juce::PropertiesFile* prefs = nullptr;
    juce::Image face = juce::ImageCache::getFromMemory (BinaryData::smile_png, BinaryData::smile_pngSize).rescaled (64, 64);
    struct Spike { float x, h; bool top, passed; };
    std::vector<Spike> spikes;
    float y = 100, vy = 0, gap = 0, angle = 0, road = 0;
    int score = 0, level = 1;
    bool running = false, up = false, dead = false, record = false;

    juce::String key() const { return level == 1 ? "best" : "best" + juce::String (level); }
    int best() const { return prefs != nullptr ? prefs->getIntValue (key(), 0) : 0; }
    float speed() const
    {
        const float from[] = { 5, 7, 9 }, step[] = { .06f, .12f, .2f }, top[] = { 9, 13, 17 };
        return juce::jmin (top[level], from[level] + score * step[level]);
    }
    juce::Rectangle<float> button (int k) const { return { getWidth() - 372.0f + k * 120, getHeight() * .5f - 4, 110, 36 }; }
    juce::Rectangle<float> again() const { return { getWidth() - 372.0f, getHeight() * .5f + 38, 350, 26 }; }
    void start()
    {
        spikes.clear(); score = 0; vy = 0; up = dead = record = false; gap = 200;
        y = getHeight() - 23.0f; running = true; startTimerHz (60);
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (running) { if (y <= 23.5f || y >= getHeight() - 23.5f) up = ! up; return; }
        for (int k = 0; k < 3; ++k) if (button (k).contains (e.position)) { level = k; start(); }
        if (dead && again().contains (e.position)) start();
        repaint();
    }
    void timerCallback() override
    {
        if (! isShowing()) return;
        auto& r = juce::Random::getSystemRandom();
        const float low = getHeight() - 23.0f, v = speed();
        vy += up ? -1.1f : 1.1f;
        y = juce::jlimit (23.0f, low, y + vy);
        if (y <= 23.0f || y >= low) vy = 0;
        angle += (up ? -v : v) / 13.0f;          // шарик катится
        road = std::fmod (road + v, 40.0f);
        gap -= v;
        if (gap <= 0)
        {
            const int m[] = { 34, 28, 22 };
            spikes.push_back ({ getWidth() + 20.0f, 30.0f + r.nextInt (22), r.nextBool(), false });
            gap = v * m[level] + 100 + r.nextInt (m[level] * 8);
        }
        for (auto& k : spikes)
        {
            k.x -= v;
            if (! k.passed && k.x < 120) { k.passed = true; ++score; }
            if (std::abs (k.x - 140) < 18 && (k.top ? y - 10 < 10 + k.h : y + 10 > getHeight() - 10 - k.h)) running = false;
        }
        spikes.erase (std::remove_if (spikes.begin(), spikes.end(), [] (const Spike& k) { return k.x < -30; }), spikes.end());
        if (! running)
        {
            stopTimer(); dead = true;
            if (prefs != nullptr && score > best()) { record = true; prefs->setValue (key(), score); prefs->saveIfNeeded(); }
        }
        repaint();
    }
    void paint (juce::Graphics& g) override
    {
        const float w = (float) getWidth(), h = (float) getHeight();
        g.fillAll (juce::Colour (0xff070304));
        g.setColour (blood); g.fillRect (0.0f, 0.0f, w, 10.0f); g.fillRect (0.0f, h - 10, w, 10.0f);
        g.setColour (juce::Colours::black.withAlpha (.5f));
        for (float x = -road; x < w; x += 40) { g.fillRect (x, 3.0f, 14.0f, 4.0f); g.fillRect (x, h - 7, 14.0f, 4.0f); }
        for (auto& k : spikes)
        {
            juce::Path p;
            const float base = k.top ? 10 : h - 10, tip = k.top ? 10 + k.h : h - 10 - k.h;
            p.addTriangle (k.x - 16, base, k.x + 16, base, k.x, tip);
            g.setColour (blood); g.fillPath (p);
        }
        g.drawImageTransformed (face, juce::AffineTransform::scale (26.0f / face.getWidth()).translated (127, y - 13).rotated (angle, 140, y));
        g.setColour (bone); g.setFont (txt (17));
        g.drawText ("SCORE " + juce::String (score) + "    RECORD " + juce::String (best()), 190, 14, 300, 20, juce::Justification::left);
        if (running) return;
        g.setColour (blood); g.setFont (title (19));
        g.drawText ("VERITY FLIP", 190, 40, 360, 32, juce::Justification::left);
        g.setColour (bone); g.setFont (txt (17));
        g.drawText (record ? "new record!" : dead ? "you died" : "choose a mode, then click to flip", 190, 78, 360, 22, juce::Justification::left);
        const char* n[] = { "EASY", "NORMAL", "HARD" };
        for (int k = 0; k < 3; ++k)
        {
            auto b = button (k);
            g.setColour (k == level ? blood : coal); g.fillRoundedRectangle (b, 6);
            g.setColour (blood); g.drawRoundedRectangle (b, 6, 2);
            g.setColour (k == level ? hdrc : bone); g.setFont (txt (19)); g.drawText (n[k], b, juce::Justification::centred);
        }
        if (dead)
        {
            g.setColour (blood); g.fillRoundedRectangle (again(), 6);
            g.setColour (hdrc); g.drawText ("PLAY AGAIN", again(), juce::Justification::centred);
        }
    }
};

static juce::PropertiesFile::Options prefOptions()
{
    juce::PropertiesFile::Options o;
    o.applicationName = "pelmenone vst"; o.folderName = "pelmenone"; o.filenameSuffix = "settings"; o.osxLibrarySubFolder = "Application Support";
    return o;
}

class Editor : public juce::AudioProcessorEditor, juce::Timer
{
public:
    Editor (SoftBoom& s) : AudioProcessorEditor (s), synth (s)
    {
        setOpaque (true);
        setLookAndFeel (&look);
        auto step = [this] (int d) { synth.load ((synth.program + d + numPresets) % numPresets); };
        prev.onClick = [step] { step (-1); };
        next.onClick = [step] { step (1); };
        mode.onClick = [this] { synth.set (MODE, synth.get (MODE) < .5f ? 1.0f : 0.0f); };
        osc.onClick  = [this] { synth.set (OSC2, synth.get (OSC2) < .5f ? 1.0f : 0.0f); };
        for (auto* c : std::initializer_list<juce::Component*> { &nameBtn, &prev, &next, &osc, &tabSet, &tgBtn, &tabSynth, &tabFx, &saveBtn, &loadBtn, &rnd, &eTime, &eMode, &gDiv, &beatOn, &beatDiv, &list, &tabMod, &destBtn, &ftBtn, &playBtn }) addAndMakeVisible (c);

        put (SH1, 32, 228); put (WP1, 110, 228); put (LVL1, 188, 228);
        put (SH2, 322, 228); put (WP2, 416, 228); put (SEMI, 510, 228); put (DET, 604, 228);
        put (CUT, 744, 110); put (DRV, 876, 110); put (NOISE, 744, 210); put (VOL, 876, 210); put (BEATMIX, 744, 262); put (BEATSLEW, 856, 262);
        for (int i = 0; i < 4; ++i)
        {
            put (ATT + i, 36 + i * 92, 438);
            put (PUN + i, 418 + (i % 2) * 150 + 30, 362 + (i / 2) * 84);
        }
        // FX: 8 карточек, у каждой свой график и ручки
        const int fx[8][3] = { {CLIP,-1,-1}, {FOLD,-1,-1}, {CRUSH,-1,-1}, {RING,RFREQ,-1},
                               {WOB,WRATE,-1}, {GATE,-1,-1}, {ECHO,EFB,-1}, {REV,RSIZE,-1} };
        for (int c = 0; c < 8; ++c)
        {
            const int count = fx[c][1] < 0 ? 1 : 2;
            for (int k = 0; k < count; ++k)
                put (fx[c][k], (int) card (c).getCentreX() - count * 42 + k * 84 + 8, (int) card (c).getY() + 164);
        }
        put (DRUNK, 420, 606); put (DSPEED, 512, 606);
        knobs[DRUNK].setSize (54, 54); knobs[DSPEED].setSize (54, 54);
        eTime.onClick = [this] { cycle (DTIME, 5); };
        eMode.onClick = [this] { cycle (EMODE, 3); };
        gDiv.onClick  = [this] { cycle (GDIV, 3); };
        eTime.setBounds ((int) card (6).getX() + 12, (int) card (6).getY() + 134, 70, 28);
        eMode.setBounds ((int) card (6).getX() + 88, (int) card (6).getY() + 134, 142, 28);
        gDiv.setBounds ((int) card (5).getX() + 60, (int) card (5).getY() + 134, 120, 28);
        tabSynth.setBounds (236, 16, 56, 34); tabFx.setBounds (296, 16, 38, 34); tabMod.setBounds (338, 16, 52, 34);
        tabBeat.setBounds (282, 16, 54, 34);  tabList.setBounds (340, 16, 54, 34);
        tabMod.onClick = [this] { show_ (4); };
        destBtn.onClick = [this] { cycle (LFODEST, 4); };  ftBtn.onClick = [this] { cycle (FTYPE, 3); };  playBtn.onClick = [this] { cycle (PLAY, 3); };
        destBtn.setBounds (300, 240, 190, 32); ftBtn.setBounds (528, 240, 150, 32); playBtn.setBounds (30, 380, 200, 36);
        put (LFOSH, 300, 122); put (LFORATE, 372, 122); put (LFODEP, 444, 122); put (RES, 528, 122); put (FENV, 620, 122);
        put (CHORUS, 528, 374); put (PHASER, 620, 374);
        const float sz[] = { .75f, 1.0f, 1.25f, 1.5f }; const char* szn[] = { "75%", "100%", "125%", "150%" };
        for (int k = 0; k < 4; ++k)
        {
            sizeBtn[k].setButtonText (szn[k]); addAndMakeVisible (sizeBtn[k]); sizeBtn[k].setBounds (22 + k * 75, 270, 68, 34);
            sizeBtn[k].onClick = [this, k] { setSizeIndex (k); };
        }
        tabSynth.onClick = [this] { show_ (0); }; tabFx.onClick = [this] { show_ (1); };
        tabBeat.onClick = [this] { show_ (2); };  tabList.onClick = [this] { show_ (3); };
        nameBtn.onClick = [this] { show_ (3); };
        rnd.onClick = [this] { synth.randomize (cat); };
        themeBtn.onClick = [this] { setTheme ((synth.theme + 1) % 3); };
        beatOn.onClick = [this] { synth.set (BEATON, synth.get (BEATON) < .5f ? 1.0f : 0.0f); };
        beatDiv.onClick = [this] { cycle (BEATDIV, 3); };
        beatOn.setBounds (730, 108, 110, 30); beatDiv.setBounds (850, 108, 120, 30);
        const char* cn[] = { "ALL", "808", "LEAD", "PLUCK", "SYNTH", "FX" };
        for (int k = 0; k < 6; ++k)
        {
            catBtn[k].setButtonText (cn[k]); addAndMakeVisible (catBtn[k]);
            catBtn[k].setBounds (22, 108 + k * 46, 126, 36);
            catBtn[k].onClick = [this, k] { cat = k - 1; refreshList(); show_ (3); };
        }
        model.pick = [this] (int i) { synth.load (i); list.repaint(); };
        model.current = &synth.presetName;
        list.setRowHeight (30); list.setBounds (180, 108, 540, 412);
        list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        list.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
        refreshList();
        prev.setBounds (398, 16, 30, 34);  nameBtn.setBounds (432, 16, 206, 34);  next.setBounds (642, 16, 30, 34);
        rnd.setBounds (676, 16, 88, 34);   saveBtn.setBounds (768, 16, 58, 34);   loadBtn.setBounds (830, 16, 58, 34);
        tabSet.setBounds (892, 16, 100, 34);
        saveBtn.onClick = [this] { pickFile (true); };
        loadBtn.onClick = [this] { pickFile (false); };
        game.prefs = &prefs; addChildComponent (game); game.setBounds (10, 542, 980, 130);    osc.setBounds (600, 76, 96, 22);
        tabSet.onClick = [this] { show_ (5); };
        tgBtn.setButtonText ("Telegram: @pelmenone"); tgBtn.setBounds (24, 484, 290, 32);
        tgBtn.onClick = [] { juce::URL ("https://t.me/pelmenone").launchInDefaultBrowser(); };
        const char* thn[] = { "RED", "B/W", "PINK" };
        for (int k = 0; k < 3; ++k)
        {
            themeB[k].setButtonText (thn[k]); addAndMakeVisible (themeB[k]); themeB[k].setBounds (22 + k * 100, 122, 92, 36);
            themeB[k].onClick = [this, k] { setTheme (k); };
        }
        scope.ed = this; scope.setOpaque (true); addChildComponent (scope); scope.setBounds (720, 368, 258, 152);
        rnd.setButtonText ("RANDOM"); themeBtn.setButtonText ("THEME");
        setSize (1000, 680);
        setSizeIndex (prefs.getIntValue ("size", 1));
        setTheme (prefs.getIntValue ("theme", 0));
        startTimerHz (30);
    }
    ~Editor() override { setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        if (cache.isNull())
        {
            cache = juce::Image (juce::Image::RGB, 1000, 680, true);
            juce::Graphics c (cache);
            drawStatic (c);
        }
        g.drawImageAt (cache, 0, 0);
        if (page == 0) paintSynth (g); else if (page == 1) paintFx (g); else if (page == 2) paintBeat (g); else if (page == 4) paintMod (g); else if (page == 5) paintSettings (g);
        else if (page == 3)
        {
            g.setColour (bone); g.setFont (txt (22));
            g.drawText (synth.presetName, 748, 110, 230, 30, juce::Justification::centredLeft);
            g.setFont (txt (16)); g.setColour (bone.withAlpha (.7f));
            g.drawText ("presets: " + juce::String (numPresets), 748, 146, 230, 22, juce::Justification::centredLeft);
            g.drawText ("random sounds made: " + juce::String (synth.usedSeeds.size()), 748, 170, 230, 22, juce::Justification::centredLeft);
            g.drawText ("every random sound is unique", 748, 194, 230, 22, juce::Justification::centredLeft);
        }
        g.setFont (txt (15)); g.setColour (bone);
        for (int i = 1; i < N; ++i)
            if (att[i] != nullptr && knobs[i].isVisible())
                g.drawText (names[i], knobs[i].getX() - 14, knobs[i].getBottom(), knobs[i].getWidth() + 28, 18, juce::Justification::centred);
    }
    void drawStatic (juce::Graphics& g)
    {
        g.drawImage (bg, getLocalBounds().toFloat());
        g.setColour (coal); g.fillRect (0, 0, 1000, 64);
        g.setColour (blood); g.fillRect (0, 64, 1000, 2);
        {   // логотип в одну строку, красный, с подтёками
            juce::GlyphArrangement ga;
            ga.addLineOfText (title (30), "PELMENONE VST", 0, 0);
            juce::Path logo; ga.createPath (logo);
            logo.applyTransform (logo.getTransformToScaleToFit (14, 20, 200, 24, true));
            g.setColour (blood); g.fillPath (logo);
        }

        if (page == 5)
        {
            panel (g, { 10, 74, 320, 140 }, "THEME"); panel (g, { 10, 222, 320, 110 }, "WINDOW SIZE");
            panel (g, { 10, 340, 320, 190 }, "ABOUT"); panel (g, { 338, 74, 652, 456 }, "PRESET INFO");
            return;
        }
        if (page == 4)
        {
            panel (g, { 10, 74, 490, 252 }, "LFO"); panel (g, { 508, 74, 482, 252 }, "FILTER");
            panel (g, { 10, 334, 490, 200 }, "PLAY"); panel (g, { 508, 334, 482, 200 }, "SPACE FX");
            return;
        }
        if (page == 2)
        {
            panel (g, { 10, 74, 200, 456 }, "PATTERNS");  panel (g, { 218, 74, 490, 456 }, "VOLUME CURVE");
            panel (g, { 716, 74, 274, 124 }, "SWITCHES"); panel (g, { 716, 206, 274, 324 }, "BLEND");
            return;
        }
        if (page == 3)
        {
            panel (g, { 10, 74, 160, 456 }, "FOLDERS"); panel (g, { 178, 74, 548, 456 }, "PRESETS"); panel (g, { 734, 74, 256, 456 }, "INFO");
            return;
        }
        if (page == 1)
        {
            const char* n[] = { "CLIP", "FOLD", "CRUSH", "ALIEN RING", "WOBBLE", "STUTTER", "DELAY", "REVERB" };
            for (int c = 0; c < 8; ++c) panel (g, card (c), n[c]);
            panel (g, { 10, 582, 980, 90 }, "DRUNK PITCH");
            return;
        }
        const bool two = synth.get (OSC2) > .5f;
        panel (g, { 10, 74, 290, 252 }, "OSC A");
        panel (g, { 308, 74, 392, 252 }, two ? "OSC B" : "OSC B  (off)");
        panel (g, { 708, 74, 282, 252 }, "FILTER");
        panel (g, { 10, 334, 390, 200 }, "ENVELOPE");
        panel (g, { 408, 334, 292, 200 }, "PITCH");
        panel (g, { 708, 334, 282, 200 }, "OUTPUT");

    }
    void paintSynth (juce::Graphics& g)
    {
        const bool two = synth.get (OSC2) > .5f;
        for (int d = 0; d < 2; ++d)
            graph (g, screen (d), d == 0 || two ? blood : juce::Colours::grey, 200, [&] (int i)
                   { return wave (i / 100.0, synth.get (d == 0 ? SH1 : SH2), synth.get (d == 0 ? WP1 : WP2)); });


        // график огибающей
        const float a = synth.get (ATT), d = synth.get (DEC), su = synth.get (SUS), r = synth.get (REL);
        const float k = 340.0f / (a + d + r + 1.5f), top = 366, bot = 428;
        juce::Path env;
        env.startNewSubPath (32, bot);
        env.lineTo (32 + a * k, top);
        env.lineTo (32 + (a + d) * k, bot - su * (bot - top));
        env.lineTo (32 + (a + d + 1.5f) * k, bot - su * (bot - top));
        env.lineTo (372, bot);
        g.setColour (blood); g.strokePath (env, juce::PathStrokeType (2.5f));

    }
    void paintFx (juce::Graphics& g)
    {
        for (int c = 0; c < 8; ++c)
        {
            auto r = card (c).reduced (12, 0).withTrimmedTop (34).withHeight (c == 5 || c == 6 ? 94.0f : 124.0f);
            const int amt[] = { CLIP, FOLD, CRUSH, RING, WOB, GATE, ECHO, REV };
            const float v = synth.get (amt[c]);
            graph (g, r, v > 0 ? blood : juce::Colours::grey, 160, [&] (int i) -> float
            {
                const float t = i / 160.0f, x = std::sin (t * 12.566f);
                if (c == 0) return juce::jlimit (-1.0f, 1.0f, x * (1 + v * 12)) * (.6f + .4f * v);
                if (c == 1) return std::sin (x * (1 + v * 7));
                if (c == 2) { const float q = 1 + v * v * 14; return std::sin (std::floor (t * 160 / q) * q / 160 * 12.566f); }
                if (c == 3) return x * (1 - v + v * std::sin (t * synth.get (RFREQ) * .05f));
                if (c == 4) return std::sin (t * 90) * (1 - v * (.5f + .45f * std::sin (t * synth.get (WRATE) * 3)));
                if (c == 5) return std::sin (t * 90) * (std::fmod (t * (2 << (int) synth.get (GDIV)), 1.0f) > .5f ? 1 - v : 1.0f);
                if (c == 6) { const int k = (int) (t * 5); const float fb = synth.get (EMODE) > 1.5f ? (k < 2 ? 1.0f : 0.0f) : std::pow (synth.get (EFB), (float) k);
                              return std::fmod (t * 5, 1.0f) < .2f ? std::sin (t * 300) * (k == 0 ? 1.0f : v * fb) : 0.0f; }
                return std::sin (t * 200) * std::exp (-t * (8 - 7 * synth.get (RSIZE))) * (.2f + .8f * v);
            });
        }
    }
    void mouseDown (const juce::MouseEvent& e) override { mouseDrag (e); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (page == 2)
        {
            const auto g = curveBox();
            if (g.contains (e.position))
            {
                const int i = juce::jlimit (0, 15, (int) ((e.position.x - g.getX()) / g.getWidth() * 16));
                synth.set (STEP + i, juce::jlimit (0.0f, 1.0f, (g.getBottom() - e.position.y) / g.getHeight()));
            }
            for (int k = 0; k < 10; ++k)
                if (juce::Rectangle<float> (22, 108 + k * 40.0f, 176, 34).contains (e.position) && e.mouseWasClicked()) { for (int i = 0; i < 16; ++i) synth.set (STEP + i, patterns[k][i]); synth.set (BEATON, 1.0f); }
            return;
        }
        for (int d = 0; d < 2 && page == 0; ++d)
        {
            auto r = screen (d);
            if (! r.contains (e.getMouseDownPosition().toFloat())) continue;
            synth.set (d == 0 ? WP1 : WP2, juce::jlimit (0.0f, 1.0f, (e.position.x - r.getX()) / r.getWidth()));
            synth.set (d == 0 ? SH1 : SH2, juce::jlimit (0.0f, 3.0f, 3 * (r.getBottom() - e.position.y) / r.getHeight()));
        }
    }
private:
    static juce::Rectangle<float> curveBox() { return { 238, 112, 450, 370 }; }
    int cat = -1;
    void refreshList()
    {
        model.items.clear();
        for (int i = 0; i < numPresets; ++i) if (cat < 0 || presets[i].cat == cat) model.items.push_back (i);
        list.updateContent(); list.repaint();
    }
    void setTheme (int t)
    {
        t = juce::jlimit (0, 2, t);
        synth.theme = t; prefs.setValue ("theme", t); prefs.saveIfNeeded();
        const juce::uint32 acc[] = { 0xffc4000f, 0xffd9d9d9, 0xffff2f9e }, arr[] = { 0xffc4000f, 0xff0b0708, 0xffff2f9e }, hd[] = { 0xffe4e0dc, 0xff0b0708, 0xffffffff };
        blood = juce::Colour (acc[t]); arrowc = juce::Colour (arr[t]); hdrc = juce::Colour (hd[t]);
        bg = t == 0 ? juce::ImageCache::getFromMemory (BinaryData::bg_jpg, BinaryData::bg_jpgSize)
           : t == 1 ? juce::ImageCache::getFromMemory (BinaryData::bgbw_jpg, BinaryData::bgbw_jpgSize)
                    : juce::ImageCache::getFromMemory (BinaryData::bgpink_jpg, BinaryData::bgpink_jpgSize);
        look.setColour (juce::ComboBox::outlineColourId, blood);   // обводка кнопок вслед за темой
        look.setColour (juce::PopupMenu::highlightedBackgroundColourId, blood);
        sendLookAndFeelChange();
        for (auto& k : knobs) k.repaint();
        show_ (page);
    }
    void pickFile (bool saving)
    {
        const auto desk = juce::File::getSpecialLocation (juce::File::userDesktopDirectory);
        chooser = std::make_unique<juce::FileChooser> (saving ? "Save preset" : "Load preset",
                      saving ? desk.getChildFile ("my preset.pelmenone") : desk, "*.pelmenone");
        const int flags = juce::FileBrowserComponent::canSelectFiles
                        | (saving ? juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting
                                  : juce::FileBrowserComponent::openMode);
        chooser->launchAsync (flags, [this, saving] (const juce::FileChooser& fc)
        {
            const auto f = fc.getResult();
            if (f == juce::File()) return;
            if (saving) synth.savePreset (f.withFileExtension ("pelmenone")); else synth.loadPreset (f);
        });
    }
    void paintMod (juce::Graphics& g)
    {
        graph (g, { 22, 108, 262, 190 }, synth.get (LFODEP) > 0 ? blood : juce::Colours::grey, 200,
               [&] (int i) { return wave (i / 100.0, synth.get (LFOSH), 0.0f); });
        g.setColour (bone); g.setFont (txt (15));
        g.drawText ("poly = chords, mono = one note, legato = glide without retrigger", 20, 424, 470, 40, juce::Justification::topLeft);
        g.drawText ("filter env: the amp envelope opens or closes the cutoff", 520, 290, 460, 22, juce::Justification::topLeft);
    }
    struct Scope : juce::Component
    {
        Editor* ed = nullptr;
        void paint (juce::Graphics& g) override { ed->paintScope (g); }
    };
    void paintScope (juce::Graphics& g)
    {
        int start = (synth.scopePos.load() + 2048 - 1200) & 2047;
        for (int i = 0; i < 500; ++i, start = (start + 1) & 2047)
            if (synth.scope[start] <= 0 && synth.scope[(start + 1) & 2047] > 0) break;
        graph (g, { 0, 0, 258, 152 }, bone, 130, [&] (int i) { return synth.scope[(start + i * 4) & 2047]; });
    }
    void setSizeIndex (int k)
    {
        const float sz[] = { .75f, 1.0f, 1.25f, 1.5f };
        k = juce::jlimit (0, 3, k);
        scale = sz[k]; setScaleFactor (scale); prefs.setValue ("size", k); prefs.saveIfNeeded();
    }
    void parentHierarchyChanged() override
    {
        if (auto* peer = getPeer()) peer->setCurrentRenderingEngine (0);   // программный рендер меньше лагает
        setScaleFactor (scale);
    }
    void paintSettings (juce::Graphics& g)
    {
        g.setColour (bone); g.setFont (txt (17));
        const juce::String about[] = { "pelmenone vst 6.0", "author: pelmenone", "presets: " + juce::String (numPresets) };
        for (int k = 0; k < 3; ++k) g.drawText (about[k], 24, 378 + k * 28, 290, 24, juce::Justification::centredLeft);
        g.setFont (txt (26)); g.drawText (synth.presetName, 356, 110, 610, 34, juce::Justification::centredLeft);
        g.setFont (txt (18));
        juce::StringArray on;
        on.add (synth.get (MODE) < .5f ? "type: 808" : "type: synth");
        on.add (synth.get (OSC2) > .5f ? "oscillators: 2" : "oscillators: 1");
        for (int i : { ATT, DEC, SUS, REL, CUT }) on.add (juce::String (names[i]) + ": " + show (i, synth.get (i)));
        for (int i : { DRV, PUN, GLIDE, DET, VIB, FOLD, CRUSH, RING, WOB, GATE, ECHO, REV, DRUNK, CLIP, NOISE, FENV, LFODEP, CHORUS, PHASER })
            if (std::abs (synth.get (i)) > .001f) on.add (juce::String (names[i]) + ": " + show (i, synth.get (i)));
        for (int k = 0; k < on.size(); ++k)
            g.drawText (on[k], 356 + (k / 14) * 310, 156 + (k % 14) * 26, 300, 24, juce::Justification::centredLeft);
    }
    void paintBeat (juce::Graphics& g)
    {
        for (int k = 0; k < 10; ++k)
        {
            juce::Rectangle<float> r (22, 108 + k * 40.0f, 176, 34);
            g.setColour (coal); g.fillRoundedRectangle (r, 4);
            g.setColour (bone.withAlpha (.8f)); g.setFont (txt (17)); g.drawText (patNames[k], r.reduced (8, 0), juce::Justification::centredLeft);
        }
        const auto c = curveBox();
        graph (g, c, blood, 1, [] (int) { return 0.0f; });
        juce::Path p; p.startNewSubPath (c.getX(), c.getBottom());
        for (int i = 0; i < 16; ++i)
        {
            const float x = c.getX() + (i + .5f) * c.getWidth() / 16, y = c.getBottom() - synth.get (STEP + i) * c.getHeight();
            p.lineTo (c.getX() + i * c.getWidth() / 16, y); p.lineTo (c.getX() + (i + 1) * c.getWidth() / 16, y);
            g.setColour (bone); g.fillEllipse (x - 5, y - 5, 10, 10);
        }
        p.lineTo (c.getRight(), c.getBottom()); p.closeSubPath();
        g.setColour (blood.withAlpha (.35f)); g.fillPath (p);
        g.setColour (bone); g.setFont (txt (14));
        for (int i = 0; i < 16; ++i) g.drawText (juce::String (i + 1), (int) (c.getX() + i * c.getWidth() / 16), (int) c.getBottom() + 2, (int) (c.getWidth() / 16), 18, juce::Justification::centred);
        g.drawText ("click a pattern or draw the curve. follows host tempo", 230, 502, 470, 22, juce::Justification::centred);
    }
    static juce::Rectangle<float> screen (int d) { return d == 0 ? juce::Rectangle<float> (20, 106, 270, 114) : juce::Rectangle<float> (318, 106, 372, 114); }
    void put (int i, int x, int y)
    {
        auto& k = knobs[i];
        k.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        k.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        k.setPopupDisplayEnabled (true, true, this);
        addAndMakeVisible (k);
        k.setBufferedToImage (true);
        att[i] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (synth.state, ids[i], k);
        k.setBounds (x, y, 68, 68);
    }
    static void panel (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& name)
    {
        g.setColour (coal.withAlpha (.86f)); g.fillRoundedRectangle (r, 5);
        g.setColour (juce::Colour (0xff6a5c5e)); g.drawRoundedRectangle (r, 5, 1);
        g.setColour (blood); g.fillRect (r.getX() + 1, r.getY() + 1, r.getWidth() - 2, 24.0f);
        g.setColour (hdrc); g.setFont (txt (18));
        g.drawText (name, r.withHeight (26).reduced (9, 0), juce::Justification::centredLeft);
    }
    template <class F> static void graph (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col, int n, F f)
    {
        g.setColour (juce::Colours::black); g.fillRect (r);
        g.setColour (juce::Colour (0xff2b2426));
        for (int i = 1; i < 8; ++i) g.drawVerticalLine ((int) (r.getX() + i * r.getWidth() / 8), r.getY(), r.getBottom());
        g.drawHorizontalLine ((int) r.getCentreY(), r.getX(), r.getRight());
        juce::Path p;
        for (int i = 0; i <= n; ++i)
        {
            const float x = r.getX() + r.getWidth() * i / n;
            const float y = r.getCentreY() - juce::jlimit (-1.0f, 1.0f, (float) f (i)) * r.getHeight() * .44f;
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        g.setColour (col); g.strokePath (p, juce::PathStrokeType (2.5f));
    }
    static juce::Rectangle<float> card (int c) { return { 10.0f + (c % 4) * 247.0f, 74.0f + (c / 4) * 253.0f, 239.0f, 246.0f }; }
    void cycle (int i, int count) { synth.set (i, (float) (((int) synth.get (i) + 1) % count)); }
    void show_ (int newPage)
    {
        page = newPage;
        for (int i = 1; i < N; ++i)
        {
            const bool isFx = i == FOLD || i == CRUSH || i == CLIP || i == RING || i == WOB || i == WRATE || i == GATE || i == ECHO
                           || i == REV || i == DRUNK || (i >= EFB && i <= DSPEED);
            knobs[i].setVisible (att[i] != nullptr && (isFx ? 1 : (i == BEATMIX || i == BEATSLEW) ? 2 : (i == RES || i == FENV || i == LFOSH || i == LFORATE || i == LFODEP || i == CHORUS || i == PHASER) ? 4 : 0) == page);
        }
        eTime.setVisible (page == 1); eMode.setVisible (page == 1); gDiv.setVisible (page == 1);
        beatOn.setVisible (page == 2); beatDiv.setVisible (page == 2); list.setVisible (page == 3);
        for (auto& b : catBtn) b.setVisible (page == 3);
        for (auto& b : sizeBtn) b.setVisible (page == 5);
        for (auto& b : themeB) b.setVisible (page == 5);
        tgBtn.setVisible (page == 5); scope.setVisible (page == 0);
        game.setVisible (page == 0);
        destBtn.setVisible (page == 4); ftBtn.setVisible (page == 4); playBtn.setVisible (page == 4);
        mode.setVisible (page == 0); osc.setVisible (page == 0);
        for (int k = 0; k < 6; ++k) { catBtn[k].setColour (juce::TextButton::buttonColourId, k - 1 == cat ? blood : coal); catBtn[k].setColour (juce::TextButton::textColourOffId, k - 1 == cat ? hdrc : bone); }
        refreshList();
        juce::TextButton* tb[] = { &tabSynth, &tabFx, &tabBeat, &tabList, &tabMod, &tabSet };
        for (int k = 0; k < 6; ++k) { tb[k]->setColour (juce::TextButton::buttonColourId, page == k ? blood : coal); tb[k]->setColour (juce::TextButton::textColourOffId, page == k ? hdrc : bone); }
        rnd.setColour (juce::TextButton::buttonColourId, blood); rnd.setColour (juce::TextButton::textColourOffId, hdrc);
        cache = {};
        repaint();
    }
    // перерисовываем только то, что изменилось
    void timerCallback() override
    {
        const char* times[] = { "1/2", "1/4", "1/8 D", "1/8", "1/16" };
        const char* modes[] = { "NORMAL", "PING-PONG", "ONE SHOT" };
        const char* divs[]  = { "1/4", "1/8", "1/16" };
        mode.setButtonText (synth.get (MODE) < .5f ? "808" : "LEAD");
        osc.setButtonText (synth.get (OSC2) < .5f ? "OSC 2: OFF" : "OSC 2: ON");
        eTime.setButtonText (times[(int) synth.get (DTIME)]);
        eMode.setButtonText (modes[(int) synth.get (EMODE)]);
        gDiv.setButtonText (divs[(int) synth.get (GDIV)]);
        nameBtn.setButtonText (synth.presetName);
        const char* dests[] = { "TARGET: CUTOFF", "TARGET: PITCH", "TARGET: VOLUME", "TARGET: WARP" };
        const char* fts[] = { "LOW-PASS", "HIGH-PASS", "BAND-PASS" }, *pls[] = { "POLY", "MONO", "LEGATO" };
        destBtn.setButtonText (dests[(int) synth.get (LFODEST)]); ftBtn.setButtonText (fts[(int) synth.get (FTYPE)]);
        playBtn.setButtonText (pls[(int) synth.get (PLAY)]);
        beatOn.setButtonText (synth.get (BEATON) > .5f ? "ON" : "OFF");
        const char* bd[] = { "1/8", "1/16", "1/32" }; beatDiv.setButtonText (bd[(int) synth.get (BEATDIV)]);
        float sum = 0;
        for (int i = 0; i < N; ++i) sum = sum * 1.013f + synth.get (i) / hi[i];
        if (sum != last) { last = sum; if (synth.get (OSC2) != lastOsc) { lastOsc = synth.get (OSC2); cache = {}; } repaint(); }
        else if (page == 0)
        {
            float peak = 0;
            for (int i = 0; i < 2048; i += 16) peak = juce::jmax (peak, std::abs (synth.scope[i]));
            if (peak > .001f || lastPeak > .001f) scope.repaint();   // в тишине не перерисовываем
            lastPeak = peak;
        }
    }
    SoftBoom& synth;
    Look look;
    juce::Image bg = juce::ImageCache::getFromMemory (BinaryData::bg_jpg, BinaryData::bg_jpgSize);
    PresetList model;
    juce::PropertiesFile prefs { prefOptions() };
    Scope scope;
    juce::TextButton themeB[3], tgBtn, tabSet { "SETTINGS" }, saveBtn { "SAVE" }, loadBtn { "LOAD" }, gameBtn { "PLAY MINI GAME" };
    Game game;
    std::unique_ptr<juce::FileChooser> chooser;
    float scale = 1, lastPeak = 0;
    juce::ListBox list { "presets", &model };
    juce::TextButton catBtn[6], sizeBtn[4], tabMod { "MOD" }, destBtn, ftBtn, playBtn;
    juce::TextButton prev { "<" }, next { ">" }, mode, osc, tabSynth { "MAIN" }, tabFx { "FX" }, tabBeat { "BEAT" }, tabList { "LIST" }, eTime, eMode, gDiv, nameBtn, rnd, themeBtn, beatOn, beatDiv;
    juce::Image cache;
    int page = 0;
    float last = -1, lastOsc = -1;
    Knob knobs[N];
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att[N];
};

juce::AudioProcessorEditor* SoftBoom::createEditor() { return new Editor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SoftBoom(); }
