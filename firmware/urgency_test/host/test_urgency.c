/* test_urgency.c - host test (gcc): runs every vector in ../vectors.h through ../../common/urgency.c
 *   gcc -std=c99 -Wall -Wextra -Werror -pedantic -I../../common -I.. test_urgency.c ../../common/urgency.c -o test_urgency
 * (lives in host/ so RIOT's build of the app directory never compiles it)
 */
#include <stdio.h>

#include "vectors.h"

int main(void)
{
    int pass = 0, total_chk = 0;
    printf("%-3s %-62s %5s  %s\n", "#", "vector", "chk", "result");
    for (int i = 0; i < URG_N_VECTORS; i++) {
        urg_fail_t f[8];
        const urg_vec_t *v = &URG_VECTORS[i];
        int nf = urg_run_vector(v, NULL, NULL, f, 8);
        total_chk += v->nchk;
        printf("%-3d %-62s %5d  %s\n", i + 1, v->name, (int)v->nchk, nf ? "FAIL" : "PASS");
        for (int k = 0; k < nf && k < 8; k++) {
            printf("      tick %u: expected U%u got U%u\n", (unsigned)f[k].tick, (unsigned)f[k].expect, (unsigned)f[k].got);
        }
        pass += (nf == 0);
    }
    printf("RESULT %d/%d vectors PASS (%d checkpoints)\n", pass, URG_N_VECTORS, total_chk);
    return pass == URG_N_VECTORS ? 0 : 1;
}
