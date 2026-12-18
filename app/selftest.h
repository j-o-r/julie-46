#ifndef JULIE46_SELFTEST_H
#define JULIE46_SELFTEST_H

/*  One fixed performance for the host recorder. The device does not
 *  run it. Call selftest_before before a block and selftest_after
 *  when that block is done. */

void selftest_begin(void);
int  selftest_busy(void);
int  selftest_take_done(void);

void selftest_before(int frames);
void selftest_after(void);

#endif
