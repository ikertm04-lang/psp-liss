cmake_minimum_required(VERSION 3.11)
project(PrimerAno C)

add_executable(${PROJECT_NAME}
  src/main.c
)

target_link_libraries(${PROJECT_NAME} PRIVATE
  pspgum
  pspgu
  pspdisplay
  pspctrl
  pspge
  pspaudio
  psputils
  pspkernel
  m
)

create_pbp_file(
  TARGET ${PROJECT_NAME}
  ICON_PATH NULL
  BACKGROUND_PATH NULL
  PREVIEW_PATH NULL
  TITLE "Primer Ano: Iker y Liss"
  VERSION 01.00
)
