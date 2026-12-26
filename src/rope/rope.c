#include "rope.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#ifndef ROPE_LEAF_MAX
#define ROPE_LEAF_MAX 256u
#endif
_Static_assert(ROPE_LEAF_MAX >= 4, "UTF-8 code point must fit in leaf");
#define STACK_CAP (sizeof(size_t) * CHAR_BIT + 2u)
typedef struct Node Node;
struct Node { Node *l, *r; char *data; size_t len, left_len, height; int leaf; };
struct Rope { Node *root; size_t length; };
#ifdef CLEMENTINE_ROPE_TEST_HOOKS
static size_t calls, fail_at;
void rope_test_fail_at(size_t n) { calls=0; fail_at=n; }
void rope_test_reset(void) { calls=0; fail_at=0; }
size_t rope_test_calls(void) { return calls; }
#endif
static void *ra(size_t n) {
#ifdef CLEMENTINE_ROPE_TEST_HOOKS
    if (++calls == fail_at && fail_at) return NULL;
#endif
    return malloc(n);
}
static void destroy_nodes(Node *root) {
    Node *s[STACK_CAP]; size_t top=0; if (root) s[top++]=root;
    while (top) { Node *n=s[--top]; if (n->leaf) { free(n->data); free(n); }
        else { s[top++]=n->r; s[top++]=n->l; free(n); } }
}
static size_t width(unsigned char c) { return c<128?1:c>=0xc2&&c<=0xdf?2:c>=0xe0&&c<=0xef?3:c>=0xf0&&c<=0xf4?4:0; }
static int utf8(const unsigned char *s,size_t n) {
    size_t i=0; while(i<n) { unsigned char a=s[i]; size_t w=width(a);
        if(!w||w>n-i) return 0;
        if(w>1&&(s[i+1]<128||s[i+1]>191)) return 0;
        if(w>2&&(s[i+2]<128||s[i+2]>191)) return 0;
        if(w>3&&(s[i+3]<128||s[i+3]>191)) return 0;
        if((a==224&&s[i+1]<160)||(a==237&&s[i+1]>=160)||(a==240&&s[i+1]<144)||(a==244&&s[i+1]>=144)) return 0;
        i+=w;
    } return 1;
}
static size_t chunk(const unsigned char *p,size_t rem) { size_t n=rem<ROPE_LEAF_MAX?rem:ROPE_LEAF_MAX; while(n<rem&&(p[n]&192)==128)n--; return n; }
static size_t chunks(const unsigned char *p,size_t n) { size_t k=0; while(n){size_t x=chunk(p,n);p+=x;n-=x;k++;}return k; }
static Node *build(const unsigned char **p,size_t *rem,size_t count,int *ok) {
    Node *n,*l,*r; size_t x;
    if(count==1){ x=chunk(*p,*rem); n=ra(sizeof(*n)); if(!n){*ok=0;return NULL;} n->data=ra(x); if(!n->data){free(n);*ok=0;return NULL;} memcpy(n->data,*p,x); n->l=n->r=NULL;n->len=x;n->left_len=0;n->height=1;n->leaf=1;*p+=x;*rem-=x;return n; }
    l=build(p,rem,count/2,ok); if(!*ok)return NULL; r=build(p,rem,count-count/2,ok); if(!*ok){destroy_nodes(l);return NULL;}
    n=ra(sizeof(*n)); if(!n){destroy_nodes(l);destroy_nodes(r);*ok=0;return NULL;} n->l=l;n->r=r;n->data=NULL;n->left_len=l->len;n->len=l->len+r->len;n->height=1+(l->height>r->height?l->height:r->height);n->leaf=0;return n;
}
RopeResult rope_create(Rope **out) { Rope *r;if(out)*out=NULL;if(!out)return ROPE_ERR_ARGUMENT;r=ra(sizeof(*r));if(!r)return ROPE_ERR_ALLOC;r->root=NULL;r->length=0;*out=r;return ROPE_OK; }
RopeResult rope_from_text(const char *text,size_t len,Rope **out) {
    Rope *r; const unsigned char *p; size_t rem,k; int ok=1;
    if (out != NULL) *out = NULL;
    if (out == NULL) return ROPE_ERR_ARGUMENT;
    if (text == NULL && len != 0) return ROPE_ERR_ARGUMENT;
    if (len == 0) return rope_create(out);
    if (len > ROPE_MAX_BYTES) return ROPE_ERR_LIMIT;
    p=(const unsigned char *)text;if(memchr(p,0,len))return ROPE_ERR_NUL;if(!utf8(p,len))return ROPE_ERR_UTF8;
    r=ra(sizeof(*r));if(!r)return ROPE_ERR_ALLOC;r->root=NULL;r->length=len;rem=len;k=chunks(p,rem);r->root=build(&p,&rem,k,&ok);if(!ok){free(r);return ROPE_ERR_ALLOC;}*out=r;return ROPE_OK;
}
void rope_destroy(Rope *r){if(r){destroy_nodes(r->root);free(r);}}
RopeResult rope_length(const Rope *r,size_t *out){if(out)*out=0;if(!r||!out)return ROPE_ERR_ARGUMENT;*out=r->length;return ROPE_OK;}
static unsigned char at(const Rope *r,size_t pos){Node *n=r->root;while(!n->leaf){if(pos<n->left_len)n=n->l;else{pos-=n->left_len;n=n->r;}}return (unsigned char)n->data[pos];}
static size_t copy(const Rope *r,size_t a,size_t b,char *out){typedef struct{Node*n;size_t a,b;}F;F s[STACK_CAP];size_t top=0,c=0;if(!r->root||a==b)return 0;s[top++]=(F){r->root,a,b};while(top){F f=s[--top];Node*n=f.n;if(n->leaf){size_t z=f.b-f.a;memcpy(out+c,n->data+f.a,z);c+=z;}else{if(f.b>n->left_len)s[top++]=(F){n->r,f.a>n->left_len?f.a-n->left_len:0,f.b-n->left_len};if(f.a<n->left_len)s[top++]=(F){n->l,f.a,f.b<n->left_len?f.b:n->left_len};}}return c;}
RopeResult rope_extract(const Rope*r,size_t a,size_t b,char**out,size_t*len){size_t n;char*p;if(out)*out=NULL;if(len)*len=0;if(!r||!out||!len)return ROPE_ERR_ARGUMENT;if(a>b||b>r->length)return ROPE_ERR_RANGE;if((a&&a<r->length&&(at(r,a)&192)==128)||(b&&b<r->length&&(at(r,b)&192)==128))return ROPE_ERR_UTF8;n=b-a;if(n>SIZE_MAX-1||n>ROPE_MAX_BYTES)return ROPE_ERR_LIMIT;p=ra(n+1);if(!p)return ROPE_ERR_ALLOC;if(copy(r,a,b,p)!=n){free(p);return ROPE_ERR_RANGE;}p[n]=0;*out=p;*len=n;return ROPE_OK;}
