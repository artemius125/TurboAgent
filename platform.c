#include "agent.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>

static void display(FILE *out,const char *s,int literal){
    const unsigned char *p=(const unsigned char *)s;
    while(p && *p){
        if(literal && *p=='\\') fputs("\\\\",out);
        else if(*p=='\n' && literal) fputs("\\n",out);
        else if((*p<32 && (literal || (*p!='\n' && *p!='\t'))) || *p==127)
            fprintf(out,"\\x%02x",*p);
        else if((*p==0xc2 && p[1]>=0x80 && p[1]<=0x9f) ||
                (*p==0xe2 && ((p[1]==0x80 && p[2]>=0xaa && p[2]<=0xae) ||
                              (p[1]==0x81 && p[2]>=0xa6 && p[2]<=0xa9)))){
            p+=*p==0xc2?1:2;
            fputs("[control]",out);
        } else fputc(*p,out);
        ++p;
    }
}
void show(const char *s){display(stdout,s,0);fflush(stdout);}
static int confirm(void){
    char line[16];
    fputs("  │  \033[38;5;221mРазрешить?\033[0m  y — да   Enter — нет  ",stderr);
    fflush(stderr);
    if(!fgets(line,sizeof line,stdin))return 0;
    if(!strchr(line,'\n')){
        int c;while((c=getchar())!='\n' && c!=EOF){}
        return 0;
    }
    return !strcmp(line,"y\n") || !strcmp(line,"Y\n") || !strcmp(line,"yes\n");
}

static void diff_text(const char *s,int add){
    char *copy=strdup(s), *part=copy, *end;
    if(!copy)return;
    while(part){
        end=strchr(part,'\n');
        if(end)*end++=0;
        fputs(add?"  │  \033[38;5;78m+ ":"  │  \033[38;5;210m− ",stderr);
        display(stderr,part,1);
        fputs("\033[0m\n",stderr);
        part=end;
    }
    free(copy);
}
int approve_edit(const char *path,const char *before,const char *after){
    if(assume_yes)return 1;
    if(!isatty(0))return 0;
    fflush(stdout);
    fputs("  │  ",stderr);display(stderr,path,1);fputc('\n',stderr);
    diff_text(before,0);diff_text(after,1);
    return confirm();
}
int approve(const char *action,const char *detail){
    if(assume_yes)return 1;
    if(!isatty(0))return 0;
    fflush(stdout);
    fputs("  │  ",stderr);
    if(!strcmp(action,"bash"))fputs("$ ",stderr);
    else{display(stderr,action,1);fputs("  ",stderr);}
    display(stderr,detail,1);fputc('\n',stderr);
    return confirm();
}

#ifdef __APPLE__
#include <Security/Security.h>
#include <CoreFoundation/CoreFoundation.h>
#include <readpassphrase.h>
#define SERVICE "TurboAgent.DeepSeek"
#define ACCOUNT "api"
#define ITEM NULL,sizeof(SERVICE)-1,SERVICE,sizeof(ACCOUNT)-1,ACCOUNT
static void wipe(char *p,size_t n){volatile char *v=p;while(n--)*v++=0;}
int init_key(void){
    UInt32 len=0;
    void *data=NULL;
    char buf[1025];
    int ok=0;
    if(getenv("DEEPSEEK_API_KEY"))return 1;
    if(getenv("TURBOAGENT_URL"))return 0;
    if(SecKeychainFindGenericPassword(ITEM,&len,&data,NULL)!=errSecSuccess)return 0;
    if(len && len<sizeof buf){
        memcpy(buf,data,len);buf[len]=0;
        ok=setenv("DEEPSEEK_API_KEY",buf,1)==0;
        wipe(buf,sizeof buf);
    }
    SecKeychainItemFreeContent(NULL,data);
    return ok;
}
int save_key(void){
    char buf[1025];
    SecKeychainItemRef item=NULL;
    OSStatus rc;
    if(!readpassphrase("DeepSeek API key: ",buf,sizeof buf,RPP_REQUIRE_TTY) || !*buf)return 1;
    if(strlen(buf)<8 || strspn(buf,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.~+/=")!=strlen(buf)){
        wipe(buf,sizeof buf);fputs("Проверьте формат ключа.\n",stderr);return 1;
    }
    rc=SecKeychainFindGenericPassword(ITEM,NULL,NULL,&item);
    if(rc==errSecItemNotFound)
        rc=SecKeychainAddGenericPassword(ITEM,strlen(buf),buf,NULL);
    else if(rc==errSecSuccess)
        rc=SecKeychainItemModifyAttributesAndData(item,NULL,strlen(buf),buf);
    if(item)CFRelease(item);
    wipe(buf,sizeof buf);
    if(rc)fprintf(stderr,"Keychain error %ld\n",(long)rc);
    else puts("Ключ сохранён в Связке ключей.");
    return rc!=0;
}
#else
int init_key(void){return getenv("DEEPSEEK_API_KEY")!=NULL;}
int save_key(void){fprintf(stderr,"Keychain requires macOS. Set DEEPSEEK_API_KEY.\n");return 1;}
#endif
