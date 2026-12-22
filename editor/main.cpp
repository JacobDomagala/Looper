#include "core/config.hpp"
#include "editor.hpp"

int
main(int argc, char** argv) // NOLINT(misc-const-correctness)
{
   looper::LoadConfigFromArgs(argc, argv);

   looper::Editor editor;
   editor.MainLoop();

   return EXIT_SUCCESS;
}
