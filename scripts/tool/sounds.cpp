// Makes the sounds of OpenWave's interface. They are written here note by note, so nothing is sampled from anywhere else.
#include "base.h"

#include <cmath>
#include <cstdint>
#include <random>

namespace {

constexpr int rate = 48000;
using Track = std::vector<double>;

struct Part {
    double multiple, share, speed;     // times the note's pitch, loudness, how fast it dies away
};
using Voice = std::vector<Part>;
const Voice wood = {{1, 1.0, 1.0}, {3.93, 0.32, 3.4}, {9.2, 0.07, 6.0}};
const Voice soft = {{1, 1.0, 1.0}, {2, 0.18, 1.4}};

double pitch(int half_tones)     // above A4
{
    return 440 * std::pow(2.0, half_tones / 12.0);
}
const double e5 = pitch(7), a5 = pitch(12), b5 = pitch(14);

Track silence(double seconds)
{
    return Track(size_t(seconds * rate), 0.0);
}

void strike(Track &track, double start, double frequency, double seconds, double loudness, const Voice &voice)
{
    const int first = int(start * rate), count = std::min(int(seconds * rate), int(track.size()) - first);
    for (const Part &part : voice) {
        double phase = 0;
        for (int i = 0; i < count; ++i) {
            const double t = double(i) / rate;
            phase += 2 * M_PI * frequency * part.multiple / rate;
            const double attack = std::min(1.0, t / 0.004), fade = std::min(1.0, (count - i) / (0.01 * rate));
            track[size_t(first + i)] += loudness * part.share * attack * fade * std::exp(-t * part.speed * 5 / seconds) * std::sin(phase);
        }
    }
}

// The start of the noise for a click. Another way to seed it would change the sounds.
struct Seed {
    using result_type = uint32_t;
    template <typename Iterator>
    void generate(Iterator begin, Iterator end) const
    {
        const size_t size = size_t(end - begin);
        uint32_t last = 19650218;
        std::vector<uint32_t> state = {last};
        for (uint32_t i = 1; i < size; ++i)
            state.push_back(last = 1812433253u * (last ^ (last >> 30)) + i);
        size_t at = 1;
        const auto next = [&] {
            if (++at >= size) {
                state[0] = state[size - 1];
                at = 1;
            }
        };
        for (size_t i = 0; i < size; ++i, next())
            state[at] = (state[at] ^ ((state[at - 1] ^ (state[at - 1] >> 30)) * 1664525u)) + value;
        for (size_t i = 1; i < size; ++i, next())
            state[at] = (state[at] ^ ((state[at - 1] ^ (state[at - 1] >> 30)) * 1566083941u)) - uint32_t(at);
        state[0] = 0x80000000u;
        std::copy(state.begin(), state.end(), begin);
    }
    uint32_t value;
};

void click(Track &track, double start, double seconds, double loudness, uint32_t seed)
{
    Seed sequence = {seed};
    std::mt19937 noise(sequence);
    double last = 0;
    const int first = int(start * rate);
    for (int i = 0; i < int(seconds * rate); ++i) {
        const double high = noise() >> 5, low = noise() >> 6;
        last += 0.45 * ((-1 + 2 * ((high * 67108864 + low) / 9007199254740992.0)) - last);
        track[size_t(first + i)] += loudness * last * std::exp(-double(i) / rate * 6 / seconds);
    }
}

Track lock()
{
    Track track = silence(0.2);
    click(track, 0, 0.03, 0.8, 1);
    strike(track, 0.02, e5, 0.14, 0.5, wood);
    return track;
}

Track unlock()
{
    Track track = silence(0.26);
    strike(track, 0, e5, 0.13, 0.45, wood);
    strike(track, 0.07, b5, 0.18, 0.5, wood);
    return track;
}

Track screenshot()
{
    Track track = silence(0.24);
    click(track, 0, 0.05, 1.0, 2);
    click(track, 0.09, 0.11, 0.8, 3);
    return track;
}

Track volume()
{
    Track track = silence(0.09);
    strike(track, 0, a5, 0.08, 0.5, soft);
    return track;
}

struct Sound {
    const char *name;
    Track (*make)();
    double loudness;     // of the highest peak, out of 1
};
const Sound sounds[] = {{"lock", lock, 0.3}, {"unlock", unlock, 0.3}, {"screenshot", screenshot, 0.35}, {"volume", volume, 0.25}};

std::string number(uint32_t value, int bytes)
{
    std::string text;
    for (; bytes > 0; --bytes, value >>= 8)
        text += char(value & 255);
    return text;
}

std::string wav(const Track &track, double loudness)
{
    double highest = 0;
    for (const double value : track)
        highest = std::max(highest, std::abs(value));
    const double scale = loudness * 32767 / highest;
    std::string samples;
    for (const double value : track)
        samples += number(uint32_t(int32_t(std::nearbyint(value * scale))), 2);
    return "RIFF" + number(uint32_t(36 + samples.size()), 4) + "WAVEfmt " + number(16, 4) + number(1, 2) + number(1, 2) + number(rate, 4)
        + number(rate * 2, 4) + number(2, 2) + number(16, 2) + "data" + number(uint32_t(samples.size()), 4) + samples;
}

} // namespace

int sounds_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool make-sounds [--output FOLDER]\n"
                           "Makes the interface's sounds. The WAV files are kept in the Ocean repository; run this after changing one.");
    const Path folder = options.value("--output", root() / "OceanLauncher/OceanLauncher/sounds/ui");
    options.rest(0, 0);
    make_folders(folder);
    for (const Sound &sound : sounds) {
        const Path file = folder / (std::string(sound.name) + ".wav");
        write(file, wav(sound.make(), sound.loudness));
        say(file);
    }
    return 0;
}
