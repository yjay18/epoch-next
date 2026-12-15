# Epoch Next's packaged resources, hooked from UI/cmake/ResourceFiles.cmake.

list(REMOVE_ITEM 48x48_ICONS
    "${LADYBIRD_SOURCE_DIR}/Base/res/icons/48x48/app-browser.png"
)
list(APPEND 48x48_ICONS
    "${LADYBIRD_SOURCE_DIR}/Dot/Icons/app-browser.png"
)

list(REMOVE_ITEM INTERNAL_RESOURCES
    "${LADYBIRD_SOURCE_DIR}/Base/res/ladybird/ladybird.css"
)
list(APPEND INTERNAL_RESOURCES
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/ladybird.css"
)

list(REMOVE_ITEM ABOUT_PAGES
    "${LADYBIRD_SOURCE_DIR}/Base/res/ladybird/about-pages/newtab.html"
    "${LADYBIRD_SOURCE_DIR}/Base/res/ladybird/about-pages/welcome.css"
    "${LADYBIRD_SOURCE_DIR}/Base/res/ladybird/about-pages/welcome.html"
    "${LADYBIRD_SOURCE_DIR}/Base/res/ladybird/about-pages/welcome.js"
)
# About pages are looked up by basename. Keep the old bookmarks working
# and build both names from a single source, including for installed bundles.
foreach(suffix IN ITEMS "" "-settings")
    configure_file("${LADYBIRD_SOURCE_DIR}/Dot/Pages/dot${suffix}.html" "${CMAKE_BINARY_DIR}/Dot/epoch${suffix}.html" COPYONLY)
    list(APPEND ABOUT_PAGES "${CMAKE_BINARY_DIR}/Dot/epoch${suffix}.html")
endforeach()
list(APPEND ABOUT_PAGES
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/dot.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/guide.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/guide.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/dot-bridge.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/dot-settings.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/home-picker.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/home-picker.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/visualizer.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/visualizer.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/visualizer.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/compare.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/compare.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/compare.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/research.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/looks.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/tour.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/tour.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/tour.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/temporary.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/temporary.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/looks.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/looks.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/appearance.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/research.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/research.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/dashboard.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/dashboard.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/dashboard.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/dashboard-time.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/dashboard-time.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/dashboard-activity.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/dashboard-activity.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/dashboard-browser.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/dashboard-browser.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/files.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/files.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/files.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/data-chart.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/data-chart.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/spaces.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/spaces.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/spaces.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/chat.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/chat.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/chat.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/reading-list.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/reading-list.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/reading-list.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/fonts.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/newtab.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/road.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/road.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/welcome.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/welcome.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/welcome.js"
)

set(DOT_NEWTAB_CARS
    car-coupe.js
    car-ghost.js
    car-retro.js
    car-round.js
)
list(TRANSFORM DOT_NEWTAB_CARS PREPEND "${LADYBIRD_SOURCE_DIR}/Dot/Pages/cars/")

set(DOT_VISUALIZER
    bloom.js
    constellation.js
    gl.js
    glyph-rain.js
    host.js
    ink.js
    kaleidoscope.js
    liquid-metal.js
    orbit.js
    paradox-act2.js
    paradox-act3.js
    paradox-act4.js
    paradox-act5.js
    paradox-act6.js
    paradox-join.js
    paradox.js
    topography.js
    tunnel.js
    vinyl.js
)
list(TRANSFORM DOT_VISUALIZER PREPEND "${LADYBIRD_SOURCE_DIR}/Dot/Pages/visualizer/")

set(DOT_NEWTAB_THEMES
    bloom.js
    contour.js
    eclipse.js
    ferrofluid.js
    field.js
    flipdot.js
    gpu.js
    host.js
    kinetic.js
    lunar.js
    mercury.js
    moire.js
    murmuration.js
    nebula.js
    orrery.js
    pinscreen.js
    pulsar.js
    terrain.js
    theme-registry.js
    theme.css
    tide.js
    weather.js
)
list(TRANSFORM DOT_NEWTAB_THEMES PREPEND "${LADYBIRD_SOURCE_DIR}/Dot/Pages/themes/")

# Captured from the existing static scenes by TestHomeDesigns.
set(DOT_HOME_PREVIEWS
    bloom.png
    contour.png
    eclipse.png
    ferrofluid.png
    flipdot.png
    kinetic-1.png
    kinetic-2.png
    kinetic-3.png
    kinetic-4.png
    kinetic-5.png
    lunar.png
    mercury.png
    moire.png
    murmuration.png
    nebula.png
    orrery.png
    pinscreen.png
    pulsar.png
    road.png
    terrain.png
    tide.png
    weather.png
)
list(TRANSFORM DOT_HOME_PREVIEWS PREPEND "${LADYBIRD_SOURCE_DIR}/Dot/Pages/home-previews/")

set(DOT_FONTS
    Doto-OFL.txt
    Doto-Variable.ttf
    Excalifont-OFL.txt
    Excalifont-Regular.woff2
    Geist-Variable.woff2
    GeistMono-Variable.woff2
    Geist-OFL.txt
)
list(TRANSFORM DOT_FONTS PREPEND "${LADYBIRD_SOURCE_DIR}/Dot/Pages/fonts/")

set(DOT_LICENSES
    "${LADYBIRD_SOURCE_DIR}/LICENSE"
    "${LADYBIRD_SOURCE_DIR}/NOTICE"
    "${LADYBIRD_SOURCE_DIR}/Dot/Sparkle.LICENSE"
    "${LADYBIRD_SOURCE_DIR}/Dot/Core/bangs.LICENSE"
)

function(copy_dot_resources_to_build base_directory bundle_target)
    copy_resource_set(ladybird/about-pages/home-previews RESOURCES ${DOT_HOME_PREVIEWS}
        DESTINATION ${base_directory} TARGET ${bundle_target}
    )
    copy_resource_set(ladybird/about-pages/cars RESOURCES ${DOT_NEWTAB_CARS}
        DESTINATION ${base_directory} TARGET ${bundle_target}
    )
    copy_resource_set(ladybird/about-pages/visualizer RESOURCES ${DOT_VISUALIZER}
        DESTINATION ${base_directory} TARGET ${bundle_target}
    )
    copy_resource_set(ladybird/about-pages/themes RESOURCES ${DOT_NEWTAB_THEMES}
        DESTINATION ${base_directory} TARGET ${bundle_target}
    )
    copy_resource_set(ladybird/about-pages/fonts RESOURCES ${DOT_FONTS}
        DESTINATION ${base_directory} TARGET ${bundle_target}
    )
    copy_resource_set(ladybird/dot RESOURCES ${DOT_LICENSES}
        DESTINATION ${base_directory} TARGET ${bundle_target}
    )
endfunction()

function(install_dot_resources destination component)
    install(FILES ${DOT_HOME_PREVIEWS} DESTINATION "${destination}/ladybird/about-pages/home-previews" COMPONENT ${component})
    install(FILES ${DOT_NEWTAB_CARS} DESTINATION "${destination}/ladybird/about-pages/cars" COMPONENT ${component})
    install(FILES ${DOT_VISUALIZER} DESTINATION "${destination}/ladybird/about-pages/visualizer" COMPONENT ${component})
    install(FILES ${DOT_NEWTAB_THEMES} DESTINATION "${destination}/ladybird/about-pages/themes" COMPONENT ${component})
    install(FILES ${DOT_FONTS} DESTINATION "${destination}/ladybird/about-pages/fonts" COMPONENT ${component})
    install(FILES ${DOT_LICENSES} DESTINATION "${destination}/ladybird/dot" COMPONENT ${component})
endfunction()

list(APPEND ABOUT_PAGES
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/motion.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/motion.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/chat-markdown.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/chat-markdown.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/docs.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/docs-blocks.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/docs-block-editor.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/docs.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/docs-workspace.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/notes-organise.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/notes-organise.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/notes-syntax.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/docs-editor-tools.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/draw.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/draw.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/draw-core.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/draw.css"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/draw-bridge.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/panel-presets.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/notes.html"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/notes-bridge.js"
    "${LADYBIRD_SOURCE_DIR}/Dot/Pages/notes-theme.css"
)
