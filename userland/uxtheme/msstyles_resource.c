#include "msstyles_resource.h"
#include <string.h>

#define U32_MAX UINT32_MAX
static uint16_t u16(const uint8_t *p) { return (uint16_t)p[0] | (uint16_t)p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static int range(size_t n, uint32_t off, uint32_t len) { return off <= n && len <= n - off; }
static int add(uint32_t a, uint32_t b, uint32_t *o) { if (b > U32_MAX-a) return 0; *o=a+b; return 1; }

static int rva_file(const MsResourceFile *f, uint32_t rva, uint32_t len, uint32_t *off)
{
    const uint8_t *s=f->file+f->section_offset;
    for (unsigned i=0;i<f->section_count;i++,s+=40) {
        uint32_t vs=u32(s+8), va=u32(s+12), raw=u32(s+20), rs=u32(s+16), span=vs>rs?vs:rs;
        if (rva>=va && rva-va<span && len<=span-(rva-va)) {
            uint32_t delta=rva-va;
            if (delta>rs || len>rs-delta || !add(raw,delta,off) || !range(f->file_size,*off,len)) return 0;
            return 1;
        }
    }
    return 0;
}
MsResourceStatus MsResourceOpen(MsResourceFile *f,const void *data,size_t size)
{
    if (!f||!data) return MSR_BAD_ARGUMENT;
    memset(f,0,sizeof(*f)); f->file=data; f->file_size=size;
    const uint8_t *b=data;
    if(size<64||b[0]!='M'||b[1]!='Z') return MSR_BAD_DOS_HEADER;
    uint32_t pe=u32(b+0x3c);
    if(!range(size,pe,24)||u32(b+pe)!=0x00004550) return MSR_BAD_PE_HEADER;
    f->section_count=u16(b+pe+6); f->optional_size=u16(b+pe+20);
    uint32_t opt=pe+24, table;
    if(!range(size,opt,f->optional_size)||f->optional_size<96) return MSR_BAD_OPTIONAL_HEADER;
    uint16_t magic=u16(b+opt); f->pe64=magic==0x20b;
    uint32_t dd=f->pe64?112:96, dirs=f->pe64?108:92;
    if((magic!=0x10b&&magic!=0x20b)||f->optional_size<dd+24||u32(b+opt+dirs)<3) return MSR_BAD_OPTIONAL_HEADER;
    f->resource_rva=u32(b+opt+dd+16); f->resource_size=u32(b+opt+dd+20);
    if(!f->resource_rva||f->resource_size<16) return MSR_NO_RESOURCES;
    if(!add(opt,f->optional_size,&table)||!range(size,table,(uint32_t)f->section_count*40)) return MSR_BAD_SECTION_TABLE;
    f->section_offset=table;
    if(!rva_file(f,f->resource_rva,f->resource_size,&f->resource_offset)) return MSR_RANGE_ERROR;
    return MSR_OK;
}

static MsResourceStatus node(const MsResourceFile *f,uint32_t rel,const uint8_t **p,uint16_t *n)
{
    uint32_t o;
    if(rel>=f->resource_size||!add(f->resource_offset,rel,&o)||!range(f->file_size,o,16)) return MSR_BAD_RESOURCE_TREE;
    *p=f->file+o; *n=(uint16_t)(u16(*p+12)+u16(*p+14));
    if(!range(f->file_size,o+16,(uint32_t)*n*8)||o+16+*n*8>f->resource_offset+f->resource_size) return MSR_BAD_RESOURCE_TREE;
    return MSR_OK;
}
static int leaf(const MsResourceFile *f,uint32_t rel,uint32_t *data,uint32_t *size,uint32_t *cp)
{
    uint32_t o;if(!add(f->resource_offset,rel,&o)||!range(f->file_size,o,16))return 0;
    uint32_t rva=u32(f->file+o),n=u32(f->file+o+4);*cp=u32(f->file+o+8);
    return n&&rva_file(f,rva,n,data)?(*size=n,1):0;
}
static int key(const MsResourceFile *f,uint32_t v,uint32_t *id,const uint16_t **s,uint16_t *len)
{
    *id=*len=0;*s=0;
    if(!(v&0x80000000)){*id=v&0xffff;return 1;}
    uint32_t rel=v&0x7fffffff,o;
    if(rel>=f->resource_size||!add(f->resource_offset,rel,&o)||!range(f->file_size,o,2))return 0;
    uint16_t n=u16(f->file+o);uint32_t bytes=(uint32_t)n*2;
    if(!range(f->file_size,o+2,bytes)||o+2+bytes>f->resource_offset+f->resource_size)return 0;
    *s=(const uint16_t *)(f->file+o+2);*len=n;return 1;
}
MsResourceStatus MsResourceEnumerate(const MsResourceFile *f,MsResourceVisitor visit,void *ctx,size_t *count)
{
    if(count)*count=0;if(!f||!f->file||!visit)return MSR_BAD_ARGUMENT;
    const uint8_t *root;uint16_t nr;MsResourceStatus st=node(f,0,&root,&nr);if(st)return st;
    size_t found=0;
    for(unsigned i=0;i<nr;i++){
        uint32_t tk=u32(root+16+i*8),to=u32(root+20+i*8);const uint8_t *names;uint16_t nn;
        if(!(to&0x80000000))return MSR_BAD_RESOURCE_TREE;
        if((st=node(f,to&0x7fffffff,&names,&nn)))return st;
        for(unsigned j=0;j<nn;j++){
            uint32_t nk=u32(names+16+j*8),no=u32(names+20+j*8);const uint8_t *langs;uint16_t nl;
            if(!(no&0x80000000))return MSR_BAD_RESOURCE_TREE;
            if((st=node(f,no&0x7fffffff,&langs,&nl)))return st;
            for(unsigned k=0;k<nl;k++){
                uint32_t lk=u32(langs+16+k*8),lo=u32(langs+20+k*8),off,n,cp;
                if(lo&0x80000000||!leaf(f,lo,&off,&n,&cp))return MSR_BAD_RESOURCE_TREE;
                MsResource r={.type_id=tk&0xffff,.name_id=nk&0xffff,.language_id=lk&0xffff,.data=f->file+off,.size=n,.codepage=cp};
                if(!key(f,tk,&r.type_id,&r.type_name,&r.type_name_len)||!key(f,nk,&r.name_id,&r.name,&r.name_len))return MSR_BAD_RESOURCE_TREE;
                found++;if(!visit(&r,ctx)){if(count)*count=found;return MSR_OK;}
            }
        }
    }
    if(count)*count=found;return MSR_OK;
}
int MsResourceNameEquals(const uint16_t *s,uint16_t n,const char *a)
{
    size_t z=strlen(a);if(!s||z!=n)return 0;for(size_t i=0;i<z;i++){uint16_t c=s[i];if(c>='a'&&c<='z')c-=32;char d=a[i];if(d>='a'&&d<='z')d-=32;if(c!=(uint8_t)d)return 0;}return 1;
}
typedef struct{const char *type;MsResourceVisitor visit;void *ctx;size_t n;} Find;
static int match(const MsResource *r,void *v){Find *f=v;if(r->type_id==0&&MsResourceNameEquals(r->type_name,r->type_name_len,f->type)){f->n++;return f->visit(r,f->ctx);}return 1;}
MsResourceStatus MsResourceFind(const MsResourceFile *f,const char *type,MsResourceVisitor cb,void *ctx,size_t *count)
{
    if(!type||!cb)return MSR_BAD_ARGUMENT;Find x={type,cb,ctx,0};MsResourceStatus s=MsResourceEnumerate(f,match,&x,0);if(count)*count=x.n;if(s)return s;return x.n?MSR_OK:MSR_NOT_FOUND;
}
static int version_cb(const MsResource *r,void *v){uint32_t *out=v;if(r->size==2)*out=u16(r->data);else if(r->size>=4)*out=u32(r->data);else return 0;return 0;}
MsResourceStatus MsResourceVersion(const MsResourceFile *f,uint32_t *v){if(!v)return MSR_BAD_ARGUMENT;*v=0;return MsResourceFind(f,"PACKTHEM_VERSION",version_cb,v,0);}

typedef struct { const char *type,*name; MsResource *out; int found; } NamedFind;
static int named_match(const MsResource *r,void *v)
{
    NamedFind *n=v;
    if(MsResourceNameEquals(r->type_name,r->type_name_len,n->type) &&
       MsResourceNameEquals(r->name,r->name_len,n->name)) { *n->out=*r;n->found=1;return 0; }
    return 1;
}
MsResourceStatus MsResourceFindNamed(const MsResourceFile *f,const char *type,const char *name,MsResource *out)
{
    if(!f||!type||!name||!out)return MSR_BAD_ARGUMENT;
    NamedFind n={type,name,out,0};MsResourceStatus s=MsResourceEnumerate(f,named_match,&n,0);
    if(s)return s;return n.found?MSR_OK:MSR_NOT_FOUND;
}
