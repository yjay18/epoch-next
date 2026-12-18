# Epoch Next's packaged resources, hooked from UI/cmake/ResourceFiles.cmake.

list(REMOVE_ITEM 48x48_ICONS
    "${LADYBIRD_SOURCE_DIR}/Base/res/icons/48x48/app-browser.png"
)
list(APPEND 48x48_ICONS
    "${LADYBIRD_SOURCE_DIR}/Epoch/Icons/app-browser.png"
)

list(REMOVE_ITEM INTERNAL_RESOURCES
    "${LADYBIRD_SOURCE_DIR}/Base/res/ladybird/ladybird.css"
)
list(APPEND INTERNAL_RESOURCES
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/ladybird.css"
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
    configure_file("${LADYBIRD_SOURCE_DIR}/Epoch/Pages/epoch${suffix}.html" "${CMAKE_BINARY_DIR}/Epoch/dot${suffix}.html" COPYONLY)
    list(APPEND ABOUT_PAGES "${CMAKE_BINARY_DIR}/Epoch/dot${suffix}.html")
endforeach()
list(APPEND ABOUT_PAGES
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/epoch.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/guide.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/guide.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/epoch-bridge.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/epoch-settings.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/home-picker.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/home-picker.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/visualizer.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/visualizer.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/visualizer.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/compare.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/compare.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/compare.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/research.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/looks.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/tour.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/tour.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/tour.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/temporary.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/temporary.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/looks.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/looks.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/appearance.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/research.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/research.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/dashboard.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/dashboard.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/dashboard.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/dashboard-time.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/dashboard-time.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/dashboard-activity.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/dashboard-activity.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/dashboard-browser.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/dashboard-browser.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/files.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/files.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/files.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/data-chart.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/data-chart.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/spaces.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/spaces.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/spaces.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/passwords.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/passwords.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/passwords.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/chat.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/chat.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/chat.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/reading-list.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/reading-list.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/reading-list.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/fonts.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/newtab.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/road.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/road.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/welcome.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/welcome.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/welcome.js"
)

set(EPOCH_NEWTAB_CARS
    car-coupe.js
    car-ghost.js
    car-retro.js
    car-round.js
)
list(TRANSFORM EPOCH_NEWTAB_CARS PREPEND "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/cars/")

set(EPOCH_VISUALIZER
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
list(TRANSFORM EPOCH_VISUALIZER PREPEND "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/visualizer/")

set(EPOCH_NEWTAB_THEMES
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
list(TRANSFORM EPOCH_NEWTAB_THEMES PREPEND "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/themes/")

# Captured from the existing static scenes by TestHomeDesigns.
set(EPOCH_HOME_PREVIEWS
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
list(TRANSFORM EPOCH_HOME_PREVIEWS PREPEND "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/home-previews/")

set(EPOCH_FONTS
    Doto-OFL.txt
    Doto-Variable.ttf
    Excalifont-OFL.txt
    Excalifont-Regular.woff2
    Geist-Variable.woff2
    GeistMono-Variable.woff2
    Geist-OFL.txt
    Nunito-Italic-Variable.woff2
    Nunito-OFL.txt
    Nunito-Variable.woff2
)
list(TRANSFORM EPOCH_FONTS PREPEND "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/fonts/")

set(EPOCH_LICENSES
    "${LADYBIRD_SOURCE_DIR}/LICENSE"
    "${LADYBIRD_SOURCE_DIR}/NOTICE"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Sparkle.LICENSE"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Core/bangs.LICENSE"
)

set(EPOCH_SCRIPTS
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/ai-marked-page.js"
)

function(copy_epoch_resources_to_build base_directory bundle_target)
    copy_resource_set(ladybird/about-pages/home-previews RESOURCES ${EPOCH_HOME_PREVIEWS}
        DESTINATION ${base_directory} TARGET ${bundle_target}
    )
    copy_resource_set(ladybird/about-pages/cars RESOURCES ${EPOCH_NEWTAB_CARS}
        DESTINATION ${base_directory} TARGET ${bundle_target}
    )
    copy_resource_set(ladybird/about-pages/visualizer RESOURCES ${EPOCH_VISUALIZER}
        DESTINATION ${base_directory} TARGET ${bundle_target}
    )
    copy_resource_set(ladybird/about-pages/themes RESOURCES ${EPOCH_NEWTAB_THEMES}
        DESTINATION ${base_directory} TARGET ${bundle_target}
    )
    copy_resource_set(ladybird/about-pages/fonts RESOURCES ${EPOCH_FONTS}
        DESTINATION ${base_directory} TARGET ${bundle_target}
    )
    copy_resource_set(ladybird/epoch RESOURCES ${EPOCH_LICENSES} ${EPOCH_SCRIPTS}
        DESTINATION ${base_directory} TARGET ${bundle_target}
    )
endfunction()

function(install_epoch_resources destination component)
    install(FILES ${EPOCH_HOME_PREVIEWS} DESTINATION "${destination}/ladybird/about-pages/home-previews" COMPONENT ${component})
    install(FILES ${EPOCH_NEWTAB_CARS} DESTINATION "${destination}/ladybird/about-pages/cars" COMPONENT ${component})
    install(FILES ${EPOCH_VISUALIZER} DESTINATION "${destination}/ladybird/about-pages/visualizer" COMPONENT ${component})
    install(FILES ${EPOCH_NEWTAB_THEMES} DESTINATION "${destination}/ladybird/about-pages/themes" COMPONENT ${component})
    install(FILES ${EPOCH_FONTS} DESTINATION "${destination}/ladybird/about-pages/fonts" COMPONENT ${component})
    install(FILES ${EPOCH_LICENSES} ${EPOCH_SCRIPTS} DESTINATION "${destination}/ladybird/epoch" COMPONENT ${component})
endfunction()

list(APPEND ABOUT_PAGES
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/motion.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/motion.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/chat-markdown.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/chat-markdown.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/docs.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/docs-blocks.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/docs-block-editor.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/docs.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/docs-workspace.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/notes-organise.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/notes-organise.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/notes-syntax.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/docs-editor-tools.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/draw.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/draw.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/draw-core.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/draw-kits.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/draw.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/draw-bridge.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/panel-presets.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/notes.html"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/notes-bridge.js"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/notes-panel.css"
    "${LADYBIRD_SOURCE_DIR}/Epoch/Pages/notes-theme.css"
)
