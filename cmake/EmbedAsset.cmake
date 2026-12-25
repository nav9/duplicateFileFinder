# Converts a text asset (for example an SVG icon) into a C++ header with a raw
# string literal. This lets the application carry its icon inside the binary,
# so the icon works from the build folder and from any install location.
#
# Inputs:
#   DFF_ASSET_FILE    source file to read
#   DFF_ASSET_HEADER  header file to write
#   DFF_ASSET_SYMBOL  C++ variable name inside namespace dupli::gui

if(NOT DEFINED DFF_ASSET_FILE OR NOT DEFINED DFF_ASSET_HEADER OR NOT DEFINED DFF_ASSET_SYMBOL)
    message(FATAL_ERROR "EmbedAsset.cmake needs DFF_ASSET_FILE, DFF_ASSET_HEADER and DFF_ASSET_SYMBOL")
endif()

file(READ "${DFF_ASSET_FILE}" _asset_content)
file(WRITE "${DFF_ASSET_HEADER}"
    "// Generated from ${DFF_ASSET_FILE}. Do not edit by hand.\n"
    "#pragma once\n\n"
    "namespace dupli::gui {\n\n"
    "inline constexpr const char* ${DFF_ASSET_SYMBOL} = R\"DFFASSET(${_asset_content})DFFASSET\";\n\n"
    "} // namespace dupli::gui\n"
)
