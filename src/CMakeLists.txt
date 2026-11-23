# Dependency direction (must never be reversed):
#   app (Qt Widgets)  ->  model (pure C++20)  ->  core (pure C++20)
#   app               ->  media (FFmpeg)      ->  core
#   app               ->  render (pure C++20) ->  model, core
# model, render and media never depend on media/each other except as listed.
add_subdirectory(core)
add_subdirectory(model)
add_subdirectory(media)
add_subdirectory(render)
add_subdirectory(app)
