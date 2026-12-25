/* P-256: the pairs of Core Vol 3 Part H appendix D.1, bad points, and that both
   sides get the same secret.  "test_p256 list" prints random cases for another program. */
#include "p256.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int n, bad;
#define C(x) do{n++;if(!(x)){bad++;printf("FAIL %d %s\n",__LINE__,#x);}}while(0)
static void hx(const char *s, u8 *o) { for (int i = 0; i < 32; i++) { unsigned v; sscanf(s + 2 * i, "%2x", &v); o[31 - i] = v; } }
static void pr(const u8 *d) { for (int i = 31; i >= 0; i--) printf("%02x", d[i]); putchar(' '); }
int main(int c, char **v)
{
	u8 a[32], b[32], A[64], B[64], w[64], s[32], t[32]; (void)v;
	if (c > 1) { for (int i = 0; i < 300; i++) { for (int j = 0; j < 32; j++) { a[j] = rand(); b[j] = i % 5 ? rand() : j < i % 32 ? rand() : 0; } a[31] &= 127; b[31] &= 127; b[0] |= 1; p256_public(a, A); p256_public(b, B); p256_shared(a, B, s); pr(a); pr(b); pr(A); pr(A + 32); pr(s); puts(""); } return 0; }
	hx("3f49f6d4a3c55f3874c9b3e3d2103f504aff607beb40b7995899b8a6cd3c1abd", a); hx("55188b3d32f6bb9a900afcfbeed4e72a59cb9ac2f19d7cfb6b4fdd49f47fc5fd", b);
	C(p256_public(a, A) == 0); hx("20b003d2f297be2c5e2c83a7e9f9a5b9eff49111acf4fddbcc0301480e359de6", w); hx("dc809c49652aeb6d63329abf5a52155c766345c28fed3024741c8ed01589d28b", w + 32); C(!memcmp(A, w, 64));
	C(p256_public(b, B) == 0); hx("1ea1f0f01faf1d9609592284f19e4c0047b58afd8615a69f559077b22faaa190", w); hx("4c55f33e429dad377356703a9ab85160472d1130e28e36765f89aff915b1214a", w + 32); C(!memcmp(B, w, 64));
	hx("ec0234a357c8ad05341010a60a397d9b99796b13b4f866f1868d34f373bfa698", w); C(p256_shared(a, B, s) == 0 && !memcmp(s, w, 32)); C(p256_shared(b, A, s) == 0 && !memcmp(s, w, 32));
	for (int i = 0; i < 64; i++) { memcpy(w, A, 64); w[i] ^= 1 << i % 8; C(p256_shared(b, w, s) != 0); }
	memset(w, 0, 64); C(p256_shared(b, w, s) != 0); memset(w, 255, 64); C(p256_shared(b, w, s) != 0); memset(a, 0, 32); C(p256_public(a, A) != 0); a[0] = 1; C(p256_public(a, A) == 0 && p256_shared(b, A, s) == 0 && !memcmp(s, B, 32));
	hx("ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551", a); C(p256_public(a, A) != 0); a[0]--; C(p256_public(a, A) == 0); a[0] = 1; memset(a + 1, 0, 31); p256_public(a, B); C(!memcmp(A, B, 32) && memcmp(A, B, 64));
	for (int i = 0; i < 100; i++) { for (int j = 0; j < 32; j++) { a[j] = rand(); b[j] = rand(); } a[31] &= 127; b[31] &= 127; p256_public(a, A); p256_public(b, B); C(p256_shared(a, B, s) == 0 && p256_shared(b, A, t) == 0 && !memcmp(s, t, 32)); }
	printf("%d checks, %d failed\n", n, bad); return bad != 0;
}
