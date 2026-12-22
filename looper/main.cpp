#include "config.hpp"
#include "game.hpp"
#include "renderer/renderer.hpp"

int
main(int argc, char** argv) // NOLINT(misc-const-correctness)
{
   looper::LoadConfigFromArgs(argc, argv);

   looper::Game game;
   game.Init();
   game.MainLoop();
   looper::renderer::Shutdown();

   return EXIT_SUCCESS;
}
