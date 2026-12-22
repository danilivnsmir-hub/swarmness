// Compiled with the NAM core (C++20, Eigen) - see CMakeLists.txt
#include "NamModel.h"

#include "NAM/dsp.h"
#include "NAM/get_dsp.h"
#include "NAM/container.h"
#include "NAM/convnet.h"
#include "NAM/linear.h"
#include "NAM/lstm.h"
#include "NAM/sequential.h"
#include "NAM/slimmable.h"
#include "NAM/wavenet/model.h"

#include <algorithm>
#include <exception>
#include <vector>

namespace
{
    // The architectures register themselves from static initialisers in their own object files.
    // A linker working from a static library only pulls in object files something refers to (and
    // dead-strips unused data), so load() refers to each one through volatile reads.
    using CreateConfig = std::unique_ptr<nam::ModelConfig> (*) (const nlohmann::json&, double);
    CreateConfig const architectures[] {
        &nam::container::create_config, &nam::convnet::create_config, &nam::linear::create_config,
        &nam::lstm::create_config, &nam::sequential::create_config, &nam::wavenet::create_config
    };

    bool architecturesLinked() noexcept
    {
        bool all = true;
        for (auto f : architectures)
        {
            volatile CreateConfig p = f;
            all = all && p != nullptr;
        }
        return all;
    }
}

struct NamModel::Impl
{
    std::unique_ptr<nam::DSP> dsp;
    double sampleRate = 48000.0;
    int maxBlock = 0;
};

/** An LSTM's weights are read without a check of how many there are (the other architectures compare them). */
static std::string lstmProblem (const nlohmann::json& j)
{
    if (j.value ("architecture", std::string()) != "LSTM")
        return {};
    const auto& c = j.at ("config");
    const auto in = c.at ("input_size").get<long long>(), hidden = c.at ("hidden_size").get<long long>(), layers = c.at ("num_layers").get<long long>();
    const auto out = c.value ("out_channels", 1LL);
    if (in < 1 || in > 1024 || hidden < 1 || hidden > 4096 || layers < 1 || layers > 64 || out < 1 || out > 16)
        return "the capture's size is out of range";
    long long needed = out * (hidden + 1);
    for (long long k = 0; k < layers; ++k)   // the gates' matrix and bias, the start state (hidden + cell)
        needed += 4 * hidden * ((k == 0 ? in : hidden) + hidden + 1) + 2 * hidden;
    return (long long) j.at ("weights").size() == needed ? std::string() : "the capture is damaged (its weights do not match its size)";
}

NamModel::NamModel() : impl (std::make_unique<Impl>()) {}
NamModel::~NamModel() = default;

std::unique_ptr<NamModel> NamModel::load (const std::string& jsonText, std::string& error)
{
    if (! architecturesLinked())
    {
        error = "NAM architectures missing";
        return nullptr;
    }
    try
    {
        const auto j = nlohmann::json::parse (jsonText);
        if (const auto problem = lstmProblem (j); ! problem.empty())
        {
            error = problem;
            return nullptr;
        }
        nam::DspLoadOptions options;
        options.prewarm = false;   // reset() prewarms at the real block size
        auto dsp = nam::get_dsp (j, options);
        if (dsp == nullptr)
        {
            error = "not a NAM model";
            return nullptr;
        }
        if (dsp->NumInputChannels() != 1 || dsp->NumOutputChannels() != 1)
        {
            error = "only mono amp captures are supported";
            return nullptr;
        }
        std::unique_ptr<NamModel> m (new NamModel());
        m->architecture = j.value ("architecture", std::string());
        if (m->architecture == "SlimmableContainer")
            m->architecture = "A2";
        const double sr = dsp->GetExpectedSampleRate();
        if (sr > 0.0 && ! (sr >= 8000.0 && sr <= 192000.0))
        {
            error = "the capture's sample rate is out of range";
            return nullptr;
        }
        m->impl->sampleRate = sr > 0.0 ? sr : 48000.0;   // (none given: 48 kHz)
        m->impl->dsp = std::move (dsp);
        return m;
    }
    catch (const std::exception& e)
    {
        error = e.what();
    }
    catch (...)
    {
        error = "unreadable model";
    }
    return nullptr;
}

double NamModel::getSampleRate() const noexcept   { return impl->sampleRate; }
bool NamModel::hasInputLevel() const noexcept     { return impl->dsp->HasInputLevel(); }
double NamModel::getInputLevelDbu() const noexcept { return impl->dsp->GetInputLevel(); }
bool NamModel::isSlimmable() const noexcept       { return dynamic_cast<nam::SlimmableModel*> (impl->dsp.get()) != nullptr; }
void NamModel::setSize (double size01)
{
    if (auto* s = dynamic_cast<nam::SlimmableModel*> (impl->dsp.get()))
        s->SetSlimmableSize (std::clamp (size01, 0.0, 1.0));
}
bool NamModel::hasLoudness() const noexcept       { return impl->dsp->HasLoudness(); }
double NamModel::getLoudnessDb() const noexcept   { return impl->dsp->GetLoudness(); }

void NamModel::reset (int maxBlockSize)
{
    impl->maxBlock = std::max (1, maxBlockSize);
    impl->dsp->ResetAndPrewarm (impl->sampleRate, impl->maxBlock);
}

void NamModel::process (const float* in, float* out, int numSamples) noexcept
{
    while (numSamples > 0)
    {
        const int n = std::min (numSamples, impl->maxBlock);
        float* inputs[1] { const_cast<float*> (in) };
        float* outputs[1] { out };
        impl->dsp->process (inputs, outputs, n);
        in += n;
        out += n;
        numSamples -= n;
    }
}
