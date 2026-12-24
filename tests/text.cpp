// File name and tag text conversion; tests/player.py builds and runs this.
#include "../src/player/text.hh"
#include <cstdio>
#include <cstring>
#include <cassert>
int main(){ char b[64]; auto u=[&](const char*s){Text t(b,sizeof b); t.utf8((const u8*)s,strlen(s)); return b;};
 auto is=[&](const char*s,const char*w){ if(strcmp(u(s),w)){printf("FAIL %s\n",s); for(char*p=b;*p;p++)printf("%02x ",(u8)*p); puts(""); return 1;} return 0;}; int f=0;
 f+=is("Constru\u00e7\u00e3o","Constru\xe7\xe3o"); f+=is("Construc\u0327a\u0303o","Constru\xe7\xe3o"); f+=is("E\u0301 u\u0308 N\u0303 o\u0302 A\u030a i\u0308","\xc9 \xfc \xd1 \xf4 \xc5 \xef");
 f+=is("it\u2019s \u201cok\u201d \u2013 \u65e5\U0001F3B5","it's \"ok\" - ??"); f+=is("x\u0303","x"); u8 le[]={'a',0,0xe9,0,0,0}; Text t(b,64); t.utf16(le,6,false); f+=strcmp(b,"a\xe9")!=0;
 puts(f?"text: FAILED":"text: ok"); return f; }
