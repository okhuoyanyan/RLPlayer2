// Read identical local WAV bytes through both production decoders, offline.
#include "audio/cloud_wav_stream.h"
#include "net/json.h"
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    try {
        using namespace rta::audio;
        const auto reference = read_wav(argv[1]);
        const auto prepared = rta::net::json_parse(rta::platform::CloudCore::instance().prepareJson(argv[2]));
        if (prepared["mode"].s() != "range") throw std::runtime_error("range source required");
        CloudWavStream reader(prepared["path"].s());
        auto fmt = reader.format();
        if (fmt.rate != reference.rate || fmt.channels != reference.channels ||
            fmt.bits != reference.bits || fmt.isFloat != reference.isFloat || reader.frames() != reference.frames())
            throw std::runtime_error("format mismatch");
        size_t checked = 0;
        auto compare = [&](size_t pos, size_t count) {
            AudioBuffer block;
            auto got = reader.read(pos, count, block);
            auto expected = std::min(count, reference.frames() - pos);
            if (got != expected || block.frames() != expected ||
                !std::equal(block.raw.begin(), block.raw.end(), reference.raw.begin() + pos * fmt.channels))
                throw std::runtime_error("sample bits differ at frame " + std::to_string(pos));
            checked += block.raw.size();
        };
        for (size_t pos = 0; pos < reference.frames(); pos += 16381) compare(pos, 16381);
        compare(reference.frames() - 3, 10);
        compare(7, 1);
        compare(reference.frames() / 2, 233);
        compare(reference.frames(), 1);
        std::cout << checked << '\n';
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n'; return 1;
    }
}
