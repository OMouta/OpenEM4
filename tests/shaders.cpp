#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <iterator>
#include <string>

TEST_CASE("Both packaged GPU stages expose the entry point or container expected by the player") {
    for (const std::string shader : {"model", "sprite"}) {
        for (const std::string stage : {"vertex", "fragment"}) {
            std::ifstream file("shaders/" + shader + "." + stage + "." OPENEM4_SHADER_FORMAT, std::ios::binary);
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
}
