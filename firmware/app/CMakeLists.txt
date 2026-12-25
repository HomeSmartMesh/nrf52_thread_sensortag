# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(sensortag)

target_sources(app PRIVATE
  src/main.c
  src/power.c
  src/sensors.c
  src/ms8607.c
  src/veml6030.c
  src/ui.c
  src/conn.c
  src/collector.c
  src/report.c
)
