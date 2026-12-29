/* One small Markdown file per working directory. Re-read it at turn
 * boundaries so edits by the user or another tab take effect immediately. */
#ifndef __APPLE__
#define _POSIX_C_SOURCE 200809L
#endif
#include "agent.h"
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define MEMORY ".turboagent-memory.md"
#define MAX_MEMORY 8192
#define MAX_NOTE 512

/* A guard against common accidental disclosures, not a secret detector. */
static int sensitive(const char *text)
{
    static const char *markers[]={
        "password","passwd","passphrase","api_key","api-key","apikey","api key",
        "secret","token=","token:","bearer ","authorization:","private key",
        "sk-","ghp_","github_pat_","парол","Парол","ПАРОЛ","токен","Токен",
        "ключ api","api-ключ",NULL
    };
    char lower[MAX_MEMORY+1];
    size_t i;
    for(i=0;text[i];++i){
        unsigned char c=(unsigned char)text[i];
        lower[i]=(char)((c>='A'&&c<='Z') ? c+32 : c);
    }
    lower[i]=0;
    for(i=0;markers[i];++i) if(strstr(lower,markers[i]))return 1;
    return 0;
}

static int valid_text(const char *text,int multiline)
{
    const unsigned char *p=(const unsigned char *)text;
    while(*p){
        unsigned c=*p++;
        int remaining;
        if(c<128){
            if((c<32 && !(multiline && (c=='\t'||c=='\r'||c=='\n'))) || c==127)return 0;
            continue;
        }
        if(c<194 || c>244 || (c==194 && *p<160) ||
           (c==224 && *p<160) || (c==237 && *p>=160) ||
           (c==240 && *p<144) || (c==244 && *p>=144))return 0;
        remaining=c<224 ? 1 : c<240 ? 2 : 3;
        while(remaining-->0)if((*p++ & 192)!=128)return 0;
    }
    return 1;
}

/* Return a locked descriptor. Existing links, devices and non-owned files
 * are never accepted. O_EXCL creates a private file only after consent. */
static int load_locked(char *buf,int writing)
{
    struct stat s;
    int fd;
    size_t n=0;
    if(lstat(MEMORY,&s)<0){
        if(!writing || errno!=ENOENT)return -1;
        fd=open(MEMORY,O_CREAT|O_EXCL|O_RDWR|O_APPEND|O_NOFOLLOW,0600);
    }else{
        if(!S_ISREG(s.st_mode))return -1;
        fd=open(MEMORY,(writing?(O_RDWR|O_APPEND):O_RDONLY)|O_NONBLOCK|O_NOFOLLOW);
    }
    if(fd<0)return -1;
    if(flock(fd,(writing?LOCK_EX:LOCK_SH)|LOCK_NB)<0 || fstat(fd,&s)<0 ||
       !S_ISREG(s.st_mode) || s.st_uid!=geteuid() || s.st_nlink!=1 ||
       (s.st_mode&0022) || s.st_size>MAX_MEMORY)goto reject;
    while(n<=MAX_MEMORY){
        ssize_t got=read(fd,buf+n,MAX_MEMORY+1-n);
        if(got<0 && errno==EINTR)continue;
        if(got<0)goto reject;
        if(!got)break;
        n+=(size_t)got;
    }
    if(n>MAX_MEMORY || memchr(buf,0,n))goto reject;
    buf[n]=0;
    if(!valid_text(buf,1)||sensitive(buf))goto reject;
    return fd;
reject:
    close(fd);
    return -1;
}

char *project_memory(void)
{
    char buf[MAX_MEMORY+1];
    int fd=load_locked(buf,0);
    if(fd<0)return strdup("");
    close(fd);
    return strdup(buf);
}

static int duplicate(const char *buf,const char *note)
{
    size_t len=strlen(note);
    while(*buf){
        size_t n=strcspn(buf,"\n");
        if(n==len+2 && !strncmp(buf,"- ",2) && !memcmp(buf+2,note,len))return 1;
        buf+=n;
        if(*buf)++buf;
    }
    return 0;
}

char *remember(const char *note)
{
    char buf[MAX_MEMORY+1],line[MAX_NOTE+5];
    const char *result;
    int fd,ok,previous;
    size_t n,k;
    if(!note || !*note || strlen(note)>MAX_NOTE || !valid_text(note,0) ||
       strspn(note," ")==strlen(note))
        return strdup("Error: provide one UTF-8 line of at most 512 bytes.");
    if(sensitive(note))return strdup("Refused: a project note must not contain credentials.");
    fd=load_locked(buf,0);
    if(fd>=0){
        close(fd);
        if(duplicate(buf,note))return strdup("Already recorded.");
    }
    /* The CLI runs tools synchronously. Do not let --yes approve persistence. */
    previous=assume_yes;
    assume_yes=0;
    ok=approve("Записать в " MEMORY " и отправлять в API с запросами проекта",note);
    assume_yes=previous;
    if(!ok)return strdup("Denied by user");
    fd=load_locked(buf,1);
    if(fd<0)return strdup("Error: cannot safely update " MEMORY ".");
    n=strlen(buf);
    k=(size_t)snprintf(line,sizeof line,"%s- %s\n",n && buf[n-1]!='\n'?"\n":"",note);
    if(duplicate(buf,note))result="Already recorded.";
    else if(n+k>MAX_MEMORY)result="Project memory full (8 KiB). Ask the user to review it.";
    else{
        ssize_t written;
        do{written=write(fd,line,k);}while(written<0 && errno==EINTR);
        if(written!=(ssize_t)k){
            if(written>0 && ftruncate(fd,(off_t)n)<0){ close(fd);return strdup("Error: check partially written memory file."); }
            result="Error appending project note.";
        }else result=fsync(fd)?"Error syncing project note. Verify the file.":"Recorded in " MEMORY ".";
    }
    close(fd);
    return strdup(result);
}
