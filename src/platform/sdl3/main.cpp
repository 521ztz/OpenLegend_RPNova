#if defined(__ANDROID__)
#include <SDL3/SDL_main.h>
#endif

#include "sdl_application.hpp"

#if defined(__ANDROID__)
int main(int argc, char* argv[]) {
    return openlegend::platform::sdl3::run_sdl_application(argc, argv);
}
#else
int main(const int argc, const char* const* argv) {
    return openlegend::platform::sdl3::run_sdl_application(argc, argv);
}
#endif
