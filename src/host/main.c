#include "host.h"

#include <stdio.h>

int main(int argc, char **argv) {
  const char *path = argc > 1 ? argv[1] : "out/demo.wav";
  if (host_demo(path) != 0) {
    fprintf(stderr, "demo failed\n");
    return 1;
  }
  printf("wrote %s\n", path);
  return 0;
}
