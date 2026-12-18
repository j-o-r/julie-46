/* Stream atomics. The device does not allocate stream buffers, so these
 * are plain accesses. The test-and-set keeps the pointer in r0 until
 * the old value has been read: the compiler reused r0 and stored through
 * the old value. */
	.text
	.globl __sync_lock_test_and_set_4
	.type __sync_lock_test_and_set_4,@function
__sync_lock_test_and_set_4:
	r2 = [r0+0]
	[r0+0] = r1
	r0 = r2
	rts
	.size __sync_lock_test_and_set_4, .-__sync_lock_test_and_set_4

	.globl __sync_val_compare_and_swap_4
	.type __sync_val_compare_and_swap_4,@function
__sync_val_compare_and_swap_4:
	r3 = [r0+0]
	if (r3 == r1) {
		[r0+0] = r2
	}
	r0 = r3
	rts
	.size __sync_val_compare_and_swap_4, .-__sync_val_compare_and_swap_4

	.globl __atomic_store_8
	.type __atomic_store_8,@function
__atomic_store_8:
	r3 = r2
	r2 = r1
	d[r0+0] = r3_r2
	rts
	.size __atomic_store_8, .-__atomic_store_8

	.globl __atomic_load_8
	.type __atomic_load_8,@function
__atomic_load_8:
	r1_r0 = d[r0+0]
	rts
	.size __atomic_load_8, .-__atomic_load_8
