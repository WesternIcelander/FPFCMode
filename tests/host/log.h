#pragma once
#include <stdio.h>
#define LOG(fmt, ...) printf("[FPFC] " fmt "\n", ##__VA_ARGS__)
