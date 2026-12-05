/* Checks that kernoise.h's LCG, compiled the way the Linux DSP is
 * (-include compat/windows.h -DFXSOUND_LLP64), produces the sequence MSVC's
 * 32-bit unsigned long arithmetic does: computed here with uint32_t. */
#include <stdint.h>
#include <stdio.h>
#include "kernoise.h"

int main(void)
{
	unsigned long seed = 12345;    /* `unsigned long` is 32 bits here, as on Windows */
	uint32_t ref = 12345;
	for (int i = 0; i < 1000000; i++) {
		seed = KERNOISE_LCG(seed);
		ref = (uint32_t)(3141592621u * ref + 2718282829u) % 4294967291u;
		if ((uint32_t)seed != ref) {
			printf("FAIL at %d: %lu vs %u\n", i, (unsigned long)seed, ref);
			return 1;
		}
	}
	printf("PASS kernoise LCG matches 32-bit unsigned arithmetic (1e6 steps, sizeof(unsigned long)=%d)\n", (int)sizeof(seed));
	return 0;
}
