#include "triangle.hpp"
#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <iterator>
#include <string>

TEST_CASE("The synthetic upload contains tightly packed opaque RGBA texels") {
    REQUIRE(triangle::rgba.size() == triangle::width * triangle::height * 4);
    for (std::size_t i = 3; i < triangle::rgba.size(); i += 4) {
        REQUIRE(triangle::rgba[i] == 255);
    }
}

TEST_CASE("Both packaged GPU stages expose the entry point or container expected by the player") {
    for (const std::string stage : {"vertex", "fragment"}) {
        std::ifstream file("shaders/triangle." + stage + "." OPENEM4_SHADER_FORMAT, std::ios::binary);
        REQUIRE(file.is_open());
        const std::string data{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
#ifdef _WIN32
        REQUIRE(data.starts_with("DXBC"));
        REQUIRE(data.find("DXIL") != std::string::npos);
#else
        REQUIRE(data.find(stage + " main0_out main0(") != std::string::npos);
#endif
    }
}
