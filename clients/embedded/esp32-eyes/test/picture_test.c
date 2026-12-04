// The scale that covers an eye: a camera photo shrinks, a small picture stays as it is
#include <assert.h>
#include <stdio.h>

#include "picture.h"

int main(void) {
  assert(picture_scale(240, 240) == 0);
  assert(picture_scale(1024, 768) == 1);   // 512 x 384
  assert(picture_scale(1920, 1080) == 2);  // 480 x 270
  assert(picture_scale(4000, 3000) == 3);  // never past 1/8
  assert(picture_scale(160, 120) == 0);    // smaller: centred on black
  assert(picture_scale(960, 300) == 0);    // a wide strip keeps its height
  puts("picture ok");
}
