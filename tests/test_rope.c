#include "rope.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void rope_test_fail_at(size_t); void rope_test_reset(void); size_t rope_test_calls(void);
int main(void) {
    Rope *r=(Rope *)1; char *s=(char *)1; size_t n=9; RopeResult e;
    assert(rope_create(&r)==ROPE_OK); assert(rope_length(r,&n)==ROPE_OK&&n==0);
    assert(rope_extract(r,0,0,&s,&n)==ROPE_OK&&s&&n==0&&!s[0]); free(s); rope_destroy(r);
    { const char text[]="abcd\r\nefghijklm"; assert(rope_from_text(text,sizeof(text)-1,&r)==ROPE_OK);
      assert(rope_extract(r,0,sizeof(text)-1,&s,&n)==ROPE_OK&&n==sizeof(text)-1&&!memcmp(s,text,n));free(s);
      assert(rope_extract(r,4,5,&s,&n)==ROPE_OK&&n==1&&s[0]=='\r');free(s);
      assert(rope_extract(r,5,6,&s,&n)==ROPE_OK&&n==1&&s[0]=='\n');free(s);
      assert(rope_extract(r,5,4,&s,&n)==ROPE_ERR_RANGE&&!s&&!n);
      rope_destroy(r); }
    { const char bad[]={ (char)0xc0, 0 }; assert(rope_from_text(bad,2,&r)==ROPE_ERR_NUL&&!r); }
    { const char bad[]={ (char)0xed,(char)0xa0,(char)0x80 }; assert(rope_from_text(bad,3,&r)==ROPE_ERR_UTF8); }
    assert(rope_from_text("x",ROPE_MAX_BYTES+1,&r)==ROPE_ERR_LIMIT&&!r);
    rope_test_fail_at(1); assert(rope_create(&r) == ROPE_ERR_ALLOC && r == NULL);
    for (size_t i = 1; i <= 6; i++) {
        rope_test_fail_at(i); e = rope_from_text("abcdefghijk", 11, &r);
        if (e == ROPE_OK) rope_destroy(r); else assert(e == ROPE_ERR_ALLOC && r == NULL);
    }
    rope_test_reset(); assert(rope_from_text("abcdefghijk", 11, &r) == ROPE_OK);
    rope_test_fail_at(1); assert(rope_extract(r, 0, 0, &s, &n) == ROPE_ERR_ALLOC && s == NULL && n == 0);
    rope_test_fail_at(1); assert(rope_extract(r, 1, 10, &s, &n) == ROPE_ERR_ALLOC && s == NULL && n == 0);
    rope_test_reset(); rope_destroy(r);
    puts("rope tests passed"); return 0;
}
