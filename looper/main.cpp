#include "game.hpp"
#include "renderer/renderer.hpp"

int
main(int /* argc */, char** /* argv */)
{
   looper::Game game;
   game.Init("GameInit.json");
   game.MainLoop();
   looper::renderer::Shutdown();

   return EXIT_SUCCESS;
}
