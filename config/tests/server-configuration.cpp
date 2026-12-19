#include "ServerConfiguration.h"

#include <cassert>
#include <cstdint>
#include <exception>
#include <limits>
#include <stdexcept>
#include <string>

int main(int argc, char** argv)
{
    if (argc != 2)
        return 2;

    const std::string path(argv[1]);
    const std::string section("Server\\Network");
    const std::string text(u8"Réseau");
    ServerConfiguration config;
    config.Open(path, true);
    config.BeginInitialization();
    config.AddSection(section);
    config.Set(section, "Label", &text, 0);
    config.Close();

    config.Open(path);
    try {
        config.Validate();
        throw std::logic_error("A rolled-back configuration must be invalid");
    } catch (const std::runtime_error&) {
    }

    config.BeginInitialization();
    config.AddSection(section);
    config.Set(section, "Label", &text, 0);
    config.Set(section, "RECV_PORT", nullptr, 11677);
    config.Set(section, "Mask", nullptr, std::numeric_limits<std::uint32_t>::max());
    config.Commit();
    config.Close();

    config.Open(path);
    config.Validate();
    std::string label;
    std::uint32_t number = 0;
    assert(config.HasSection("server\\network"));
    assert(config.ReadText(section, "label", label) && label == text);
    assert(!config.ReadText(section, "RECV_PORT", label));
    assert(!config.ReadInteger(section, "Label", number));
    assert(config.ReadInteger(section, "recv_port", number) && number == 11677);
    assert(config.ReadInteger(section, "Mask", number) &&
           number == std::numeric_limits<std::uint32_t>::max());
    config.Remove(section, "Label");
    assert(!config.ReadText(section, "Label", label));

    try {
        config.BeginInitialization();
        throw std::logic_error("An existing configuration must not be overwritten");
    } catch (const std::runtime_error&) {
        config.Close();
    }
    config.Open(path);
    config.Validate();
    assert(config.ReadInteger(section, "RECV_PORT", number) && number == 11677);
}
