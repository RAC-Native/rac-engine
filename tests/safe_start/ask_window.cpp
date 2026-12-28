// The question in its real window (ask_glfw.h), and a "game" that ends in the way it is told: see CMakeLists.txt.
#include <GLFW/glfw3.h>

#include <rac/safe_start/ask_glfw.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

int main(int argc, char** argv) {
    rac::crash::Options o;
    o.title = "Safe Start Test";
    o.version = "1.2.3";
    if (rac::crash::start(o)) return 0;
    const rac::crash::LastRun last = rac::crash::last_run();
    if (!glfwInit()) return 2;
    const rac::safe_start::Answer a = rac::safe_start::start("Ratchet & Clank", "OpenGL", last);
    std::printf("answer: %s\n", a == rac::safe_start::Answer::kSafe ? "safe" : a == rac::safe_start::Answer::kNormal ? "normal" : "left");
    std::fflush(stdout);
    if (a == rac::safe_start::Answer::kLeft || argc < 2) return 0;
    const std::string how = argv[1];
    // (the game's window: its close is an end asked for, said at once)
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    GLFWwindow* w = glfwCreateWindow(320, 240, "the game", nullptr, nullptr);
    if (w == nullptr) return 2;
    glfwSetWindowCloseCallback(w, [](GLFWwindow*) { rac::crash::closing(); });
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(argc > 2 ? std::atof(argv[2]) : 1);
    while (std::chrono::steady_clock::now() < end && !glfwWindowShouldClose(w)) glfwWaitEventsTimeout(0.02);
    if (how == "crash" || (how == "close-crash" && glfwWindowShouldClose(w))) {
        volatile std::uintptr_t nowhere = 0x10;
        *reinterpret_cast<volatile int*>(nowhere) = 0;
    }
    if (how == "kill") for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));  // (until it is killed)
    glfwTerminate();
    return 0;
}
