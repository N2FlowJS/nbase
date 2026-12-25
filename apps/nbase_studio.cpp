extern "C" {
#include "nbase.h"
#include "nbase_updater.h"
}

#ifdef _WIN32

#include "win-studio/main.hpp"

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow) {
  return win_studio::run(hInst, nCmdShow);
}

#else

#include "linux-studio/main.hpp"

int main(int argc, char **argv) {
  return linux_studio::run(argc, argv);
}

#endif
