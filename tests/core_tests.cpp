#include "core/hash.hpp"
#include "core/json.hpp"
#include "core/rng.hpp"
#include "graphics/png.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const char* what, int line) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL line %d: %s\n", line, what);
    }
}

#define CHECK(condition) check((condition), #condition, __LINE__)

void testSha256() {
    using namespace seedlab::core;
    CHECK(sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256Hex("hello") == "2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824");
    const std::string longInput(1000, 'a');
    CHECK(sha256Hex(longInput).size() == 64);
    CHECK(sha256Hex(longInput) != sha256Hex(std::string(999, 'a')));
}

void testRng() {
    using namespace seedlab::core;
    Rng a(42, 7);
    Rng b(42, 7);
    Rng c(42, 8);
    bool same = true;
    bool anyDifferent = false;
    for (int i = 0; i < 64; ++i) {
        const std::uint32_t x = a.nextU32();
        const std::uint32_t y = b.nextU32();
        const std::uint32_t z = c.nextU32();
        same = same && x == y;
        anyDifferent = anyDifferent || x != z;
    }
    CHECK(same);
    CHECK(anyDifferent);
    Rng f(1);
    for (int i = 0; i < 1000; ++i) {
        const float value = f.nextFloat();
        CHECK(value >= 0.0f && value < 1.0f);
    }
    Rng r(5);
    bool rangeOk = true;
    for (int i = 0; i < 500; ++i) {
        const std::uint32_t value = r.range(3, 7);
        rangeOk = rangeOk && value >= 3 && value <= 7;
    }
    CHECK(rangeOk);
    CHECK(pcgHash(0) == pcgHash(0));
    CHECK(hash1(0) >= 0.0f && hash1(0) < 1.0f);
    CHECK(hash2(-3, 7, 1337) >= 0.0f && hash2(-3, 7, 1337) < 1.0f);
    CHECK(hash2(-3, 7, 1337) == hash2(-3, 7, 1337));
}

void testJson() {
    using namespace seedlab::core;
    const auto ok = parseJson(R"({"a": 1, "b": [true, false, null, -2.5e2], "s": "x\n\u00e9\u3042"})");
    CHECK(ok.value.has_value());
    if (ok.value) {
        const Json& root = *ok.value;
        CHECK(root.isObject());
        const Json* a = root.find("a");
        CHECK(a && a->isNumber() && a->asNumber() == 1.0);
        const Json* b = root.find("b");
        CHECK(b && b->isArray() && b->asArray().size() == 4);
        CHECK(b->asArray()[0].asBool() && !b->asArray()[1].asBool() && b->asArray()[2].isNull());
        CHECK(b->asArray()[3].asNumber() == -250.0);
        const Json* s = root.find("s");
        CHECK(s && s->asString() == "x\n\xc3\xa9\xe3\x81\x82");
        const std::string dumped = dumpJson(root);
        const auto reparsed = parseJson(dumped);
        CHECK(reparsed.value.has_value());
        if (reparsed.value)
            CHECK(dumpJson(*reparsed.value) == dumped);
    }

    CHECK(!parseJson("").value.has_value());
    CHECK(!parseJson("{").value.has_value());
    CHECK(!parseJson("{\"a\":1,}").value.has_value());
    CHECK(!parseJson("{\"a\":1,\"a\":2}").value.has_value());
    CHECK(!parseJson("[1 2]").value.has_value());
    CHECK(!parseJson("01").value.has_value());
    CHECK(!parseJson("\"\\q\"").value.has_value());
    CHECK(!parseJson("\"line\nbreak\"").value.has_value());
    CHECK(!parseJson("{\"a\":1} trailing").value.has_value());
    CHECK(parseJson("\"\\u0041\"").value.has_value());
    CHECK(parseJson("\"\\u0041\"").value->asString() == "A");
    CHECK(formatFloat(0.0f) == "0");
    CHECK(formatFloat(0.018f) == "0.018");
    CHECK(formatDouble(2.0) == "2");
}

void testPng() {
    using namespace seedlab::core;
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "seedlab_core_test.png";
    std::vector<unsigned char> pixels(4 * 2 * 4, 255);
    for (std::size_t i = 0; i < pixels.size(); ++i)
        pixels[i] = static_cast<unsigned char>((i * 37) & 0xff);
    CHECK(seedlab::graphics::writePng(path.string().c_str(), pixels.data(), 4, 2));
    std::ifstream file(path, std::ios::binary);
    unsigned char header[24]{};
    file.read(reinterpret_cast<char*>(header), sizeof header);
    CHECK(header[0] == 137 && header[1] == 80 && header[2] == 78 && header[3] == 71);
    CHECK(header[12] == 'I' && header[13] == 'H' && header[14] == 'D' && header[15] == 'R');
    CHECK(header[16] == 0 && header[17] == 0 && header[18] == 0 && header[19] == 4); // width 4
    CHECK(header[20] == 0 && header[21] == 0 && header[22] == 0 && header[23] == 2); // height 2
    file.close();
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

} // namespace

int main() {
    testSha256();
    testRng();
    testJson();
    testPng();
    if (failures != 0) {
        std::fprintf(stderr, "%d core test(s) failed\n", failures);
        return 1;
    }
    std::cout << "core tests passed\n";
    return 0;
}
