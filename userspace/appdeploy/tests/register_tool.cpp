// Test image helper: generates the manifest and the service units of bundles already placed below
// ROOT/Applications, exactly as the installer does after it unpacks a package.
#include "appdeploy/appdeploy.hpp"

#include <unistd.h>

#include <cstdio>
#include <iostream>

int main(int argc, char **argv)
{
    if (argc < 4) { std::fprintf(stderr, "usage: appdeploy-register ROOT VERSION ID...\n"); return 2; }
    appdeploy::Config config;
    config.root = argv[1];
    config.owner_uid = ::getuid();
    appdeploy::Registry registry(config);
    try {
        for (int i = 3; i < argc; ++i) {
            registry.register_bundle(argv[i], argv[2]);
            std::printf("registered %s\n", argv[i]);
        }
    } catch (const std::exception &error) {
        std::fprintf(stderr, "appdeploy-register: %s\n", error.what());
        return 1;
    }
    return 0;
}
