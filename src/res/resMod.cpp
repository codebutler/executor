/* Copyright 1986, 1989, 1990 by Abacus Research and
 * Development, Inc.  All rights reserved.
 */

/* Forward declarations in ResourceMgr.h (DO NOT DELETE THIS LINE) */

#include <base/common.h>
#include <ResourceMgr.h>
#include <FileMgr.h>
#include <MemoryMgr.h>
#include <ToolboxUtil.h>
#include <res/resource.h>
#include <mman/mman.h>
#include <file/file.h>

#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

using namespace Executor;

static LONGINT addtype(resmaphand, ResType);
static LONGINT addname(resmaphand, ConstStringPtr);

void Executor::C_SetResInfo(Handle res, INTEGER id, ConstStringPtr name)
{
    resmaphand map;
    typref *tr;
    resref *rr;
    unsigned char *sp;
    INTEGER sl;
    OSErr err;

    ROMlib_setreserr(ROMlib_findres(res, &map, &tr, &rr));
    if(LM(ResErr) != noErr)
        return;
    if(rr->ratr & resProtected)
    {
        ROMlib_setreserr(resAttrErr); /* IV-18 */
        return;
    }
    rr->rid = id;
    if(name)
    {
        sl = name[0];
        if(*(sp = (unsigned char *)*map + (*map)->namoff + rr->noff) < sl || rr->noff == -1)
        {
            SetHandleSize((Handle)map, (*map)->rh.maplen + sl + 1);
            err = MemError();
            if(ROMlib_setreserr(err))
                return;
            rr->noff = (*map)->rh.maplen - (*map)->namoff;
            (*map)->rh.maplen = (*map)->rh.maplen + sl + 1;
            sp = (unsigned char *)*map + (*map)->namoff + rr->noff;
            warning_unimplemented("we leak space here");
        }
        str255assign(sp, name);
    }
}

void Executor::C_SetResAttrs(Handle res, INTEGER attrs)
{
    resmaphand map;
    typref *tr;
    resref *rr;

    ROMlib_setreserr(ROMlib_findres(res, &map, &tr, &rr));
    if(LM(ResErr) != noErr)
        return;
    rr->ratr = attrs;
}

void Executor::C_ChangedResource(Handle res)
{
    resmaphand map;
    typref *tr;
    resref *rr;
    Size oldsize, newsize;

    ROMlib_setreserr(ROMlib_findres(res, &map, &tr, &rr));
    if(LM(ResErr) != noErr)
        return;
    if(rr->ratr & resProtected)
    {
        ROMlib_setreserr(resAttrErr); /* IV-18 */
        return;
    }
    rr->ratr |= resChanged;
    (*map)->resfatr |= mapChanged;
    if(rr->doff[0] != 0xff || rr->doff[1] != 0xff || rr->doff[2] != 0xff)
    {
        oldsize = ROMlib_SizeResource(res, false);
        newsize = GetHandleSize((Handle)rr->rhand);
        if(newsize > oldsize)
        {
            (*map)->resfatr |= mapCompact;
            rr->doff[0] = rr->doff[1] = rr->doff[2] = 0xff;
        }
    }
}

static LONGINT addtype(resmaphand map, ResType typ)
{
    typref *tr, t;
    INTEGER i;
    LONGINT off;

    WALKTR(map, i, tr)
    if(tr->rtyp == typ)
        return ((LONGINT)((char *)tr - (char *)*map));
    EWALKTR(tr)
    ROMlib_resTypesChanged();
    t.rtyp = typ;
    t.nres = -1;
    t.rloff = NAMEOFF(map) - TYPEOFF(map);
    off = (LONGINT)((char *)tr - (char *)*map);
    Munger((Handle)map, off, (Ptr) "", (LONGINT)0, (Ptr)&t, sizeof(t));
    NUMTMINUS1(map) += 1;
    MAPLEN(map) += sizeof(t);
    NAMEOFF(map) += sizeof(t);
    WALKTR(map, i, tr)
    tr->rloff = tr->rloff + sizeof(t);
    EWALKTR(tr)
    return (off);
}

static LONGINT addname(resmaphand map, ConstStringPtr name)
{
    LONGINT retval;

    if(!name || !name[0])
        retval = -1;
    else
    {
        LONGINT namelen;

        namelen = name[0] + 1;

        Munger((Handle)map, MAPLEN(map), (Ptr) "", (LONGINT)0, (Ptr)name,
               namelen);
        retval = MAPLEN(map) - NAMEOFF(map);
        MAPLEN(map) += namelen;
    }
    return retval;
}

void Executor::C_AddResource(Handle data, ResType typ, INTEGER id,
                             ConstStringPtr name)
{
    LONGINT toff, roff;
    typref *tr, *tr2;
    resref r, *rr;
    resmaphand map;
    INTEGER i, j;

    if(!data)
    {
        ROMlib_setreserr(addResFailed);
        return;
    }
    ROMlib_setreserr(noErr);
    map = ROMlib_rntohandl(LM(CurMap), (Handle *)0);
    if(!map)
    {
        ROMlib_setreserr(resFNotFound);
        return;
    }
    if(ROMlib_findmapres(map, data, &tr, &rr) == noErr)
    {
        ROMlib_setreserr(addResFailed);
        /*-->*/ return;
    }
    ROMlib_setreserr(noErr);
    toff = addtype(map, typ);
    r.rid = id;
    r.noff = addname(map, name);
    r.ratr = resChanged;
    r.doff[0] = r.doff[1] = r.doff[2] = 0xff;
    (*map)->resfatr |= mapChanged;
    r.rhand = data;
    HSetRBit(data);
    tr = (typref *)((char *)*map + toff);
#if 1
    WALKRR(map, tr, j, rr)
    if(rr->rid > id)
        break;
    EWALKRR(rr)
#else /* 0 */
    rr = (resref *)((char *)*map + (*map)->typoff + tr->rloff);
#endif /* 0 */
    roff = (LONGINT)((char *)rr - (char *)*map);
    /* roff is from the beginning of the map */
    Munger((Handle)map, roff, (Ptr) "", (LONGINT)0, (Ptr)&r,
           sizeof(resref));
    roff -= TYPEOFF(map);
    /* roff is from the beginning of the typelist */
    MAPLEN(map) += sizeof(resref);
    NAMEOFF(map) += sizeof(resref);
    tr2 = (typref *)((char *)*map + toff);
    tr2->nres = tr2->nres + 1;
    WALKTR(map, i, tr)
    if(tr->rloff >= roff && tr != tr2)
        /*  if (tr->rloff > roff)  would probably work, but I'm chicken
								      -- ctm */
        tr->rloff = tr->rloff + sizeof(resref);
    EWALKTR(tr)
}

void Executor::C_RemoveResource(Handle res)
{
    resmaphand map;
    typref *tr;
    resref *rr;
    LONGINT troff, rroff, nmoff, nlen;
    INTEGER i, j, tloss;

#if !defined(LETGCCWAIL)
    nlen = 0;
#endif /* LETGCCWAIL */

    if(!res)
    {
        ROMlib_setreserr(rmvResFailed);
        /*-->*/ return;
    }
    map = ROMlib_rntohandl(LM(CurMap), (Handle *)0);
    if(!map)
    {
        ROMlib_setreserr(resFNotFound);
        /*-->*/ return;
    }
    ROMlib_setreserr(ROMlib_findmapres(map, res, &tr, &rr));
    if(LM(ResErr) != noErr)
        /*-->*/ return;
    if(rr->ratr & resProtected)
    {
        ROMlib_setreserr(rmvResFailed);
        /*-->*/ return;
    }
    HSetState(res, HGetState(res) & ~RSRCBIT);
    troff = (char *)tr - (char *)*map;
    rroff = (char *)rr - (char *)*map;
    if(rr->noff != -1)
    {
        nmoff = rr->noff + NAMEOFF(map);
        nlen = *((unsigned char *)*map + nmoff) + 1;
        Munger((Handle)map, nmoff, (Ptr)0, nlen, (Ptr) "", (LONGINT)0);
        nmoff -= NAMEOFF(map);
        MAPLEN(map) -= nlen;
    }
    else
        nmoff = 0x7fff;
    (*map)->resfatr |= mapChanged | mapCompact;
    Munger((Handle)map, rroff, (Ptr)0, (LONGINT)sizeof(resref),
           (Ptr) "", (LONGINT)0);
    rroff -= TYPEOFF(map);
    MAPLEN(map) -= sizeof(resref);
    NAMEOFF(map) -= sizeof(resref);
    tr = (typref *)((char *)*map + troff);
    tr->nres = tr->nres - 1;
    if(tr->nres == -1)
    {
        ROMlib_resTypesChanged();
        NUMTMINUS1(map) -= 1;
        Munger((Handle)map, troff, (Ptr)0, (LONGINT)sizeof(typref), (Ptr) "",
               (LONGINT)0);
        tloss = sizeof(typref);
        MAPLEN(map) -= sizeof(typref);
        NAMEOFF(map) -= sizeof(typref);
    }
    else
        tloss = 0;
    WALKTR(map, i, tr)
    if(tr->rloff > rroff)
        tr->rloff = tr->rloff - sizeof(resref);
    tr->rloff = tr->rloff - tloss;
    WALKRR(map, tr, j, rr)
    if(rr->noff > nmoff)
        rr->noff = rr->noff - nlen;
    EWALKRR(rr)
    EWALKTR(tr)
}

/* Where the data of a resource lies takes three bytes in the map, and all of them
   set means nowhere. */
static constexpr LONGINT NOWHERE = 0xFFFFFF;

static OSErr readat(INTEGER fn, LONGINT offset, LONGINT n, void *p)
{
    OSErr err = SetFPos(fn, fsFromStart, offset);
    if(err == noErr && n > 0)
        err = FSReadAll(fn, inout(n), (Ptr)p);
    return err;
}

static OSErr writeat(INTEGER fn, LONGINT offset, LONGINT n, const void *p)
{
    OSErr err = SetFPos(fn, fsFromStart, offset);
    if(err == noErr && n > 0)
        err = FSWriteAll(fn, inout(n), (Ptr)p);
    return err;
}

static OSErr copywithin(INTEGER fn, LONGINT from, LONGINT to, LONGINT n)
{
    Byte buf[4096];
    OSErr err = noErr;
    for(LONGINT done = 0; done < n && err == noErr;)
    {
        LONGINT now = std::min<LONGINT>(sizeof(buf), n - done);
        err = readat(fn, from + done, now, buf);
        if(err == noErr)
            err = writeat(fn, to + done, now, buf);
        done += now;
    }
    return err;
}

static OSErr flushfile(INTEGER fn)
{
    ParamBlockRec pb;
    memset(&pb, 0, sizeof(pb));
    pb.ioParam.ioRefNum = fn;
    return PBFlushFile(&pb, false);
}

/* writehead: from now on the file has what `head` points to. When that fails, it
   gets the header it had. */
static OSErr writehead(INTEGER fn, reshead& head, reshead& before)
{
    OSErr err = writeat(fn, 0, sizeof(reshead), &head);
    if(err == noErr)
        err = flushfile(fn);
    if(err != noErr)
        writeat(fn, 0, sizeof(reshead), &before);
    return err;
}

/* newdata: the data of a resource that the file does not have yet, or nil */
static Handle newdata(resref *rr)
{
    Handle h = (Handle)rr->rhand;
    return (rr->ratr & resChanged) && h && *h ? h : nullptr;
}

/* datalength: how much data a resource has, where saveresfile takes it from */
static OSErr datalength(resmaphand map, resref *rr, LONGINT eof, LONGINT *np)
{
    *np = 0;
    if(Handle h = newdata(rr))
    {
        *np = GetHandleSize(h);
        return noErr;
    }
    LONGINT off = B3TOLONG(rr->doff);
    if(off == NOWHERE)
        return noErr;

    /* There are files with resources that end behind the file. What is there of
       them is kept. */
    LONGINT start = (*map)->rh.rdatoff + off + sizeof(LONGINT);
    if(start > eof)
        return noErr;
    GUEST<LONGINT> n;
    OSErr err = readat((*map)->resfn, start - sizeof(LONGINT), sizeof(n), &n);
    if(err == noErr)
        *np = std::max<LONGINT>(0, std::min<LONGINT>(n, eof - start));
    return err;
}

template<typename Fn>
static OSErr eachresource(const std::vector<resref *>& all, Fn fn)
{
    for(resref *rr : all)
        if(OSErr err = fn(rr))
            return err;
    return noErr;
}

/* savedmap: the map that the file has now, locked, or nullptr when it can't be read */
static resmaphand savedmap(INTEGER fn, const reshead& head)
{
    if(head.maplen < (LONGINT)(sizeof(resmap) + sizeof(INTEGER)))
        return nullptr;
    resmaphand saved = (resmaphand)NewHandle(head.maplen);
    if(MemError() != noErr)
        return nullptr;
    HLock((Handle)saved);
    if(readat(fn, head.rmapoff, head.maplen, (Ptr)*saved) == noErr
       && (*saved)->typoff >= (INTEGER)sizeof(resmap)
       && (*saved)->typoff <= head.maplen - (LONGINT)sizeof(INTEGER))
        return saved;
    DisposeHandle((Handle)saved);
    return nullptr;
}

/* savedoffset: where the file says that the data of this resource is, for one that
   WriteResource has put behind all else since the file was saved; NOWHERE when the
   file does not know it */
static LONGINT savedoffset(resmaphand saved, ResType type, INTEGER id)
{
    INTEGER i, j;
    typref *tr;
    resref *rr;

    WALKTANDR(saved, i, tr, j, rr)
    if(tr->rtyp == type && rr->rid == id)
        return B3TOLONG(rr->doff);
    EWALKTANDR(tr, rr)
    return NOWHERE;
}

/* indiskorder: the resources of a map as their data lies in the file, new ones last.
   The file may be open a second time, to read, with a map of its own: what does not
   change should be where that one says. The map must be locked. */
static std::vector<resref *> indiskorder(resmaphand map, const reshead& before)
{
    INTEGER i, j;
    typref *tr;
    resref *rr;
    std::vector<std::pair<LONGINT, resref *>> places;
    resmaphand saved = nullptr;
    bool lookedup = false;

    WALKTANDR(map, i, tr, j, rr)
    LONGINT off = B3TOLONG(rr->doff);
    if(off != NOWHERE && off >= before.datlen)
    {
        if(!lookedup)
            saved = savedmap((*map)->resfn, before);
        lookedup = true;
        if(saved)
            off = savedoffset(saved, tr->rtyp, rr->rid);
    }
    places.emplace_back(off, rr);
    EWALKTANDR(tr, rr)

    if(saved)
        DisposeHandle((Handle)saved);
    std::stable_sort(places.begin(), places.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<resref *> all;
    for(const auto& place : places)
        all.push_back(place.second);
    return all;
}

/* saveresfile writes the resources and the map of a file anew, without a gap.

   Nothing the file has is written over before all of the new is on the disk: it
   goes behind the old, and only then does the header, which says where data and map
   are, say so. When something fails before that, as on a full disk, the file is
   what it was, and so is the map in memory: the next try saves what this one could
   not.

   Then the new goes to the beginning of the file, where it usually is, in the same
   way. When that fails, the file is good as it is. */
static OSErr saveresfile(resmaphand map)
{
    const INTEGER fn = (*map)->resfn;
    const LONGINT first = sizeof(reshead) + sizeof(rsrvrec);
    const LONGINT maplen = (*map)->rh.maplen;

    GUEST<LONGINT> eof_s;
    OSErr err = GetEOF(fn, &eof_s);
    if(err != noErr)
        return err;
    const LONGINT eof = eof_s;

    reshead before;
    err = readat(fn, 0, sizeof(before), &before);
    if(err != noErr)
        return err;

    /* the map as it will be in the file */
    resmaphand copy = (resmaphand)NewHandle(maplen);
    err = MemError();
    if(err != noErr)
        return err;
    const SignedByte mapstate = HGetState((Handle)map);
    HLock((Handle)map);
    HLock((Handle)copy);
    BlockMoveData((Ptr)*map, (Ptr)*copy, maplen);
    auto incopy = [&](resref *rr) {
        return (resref *)((char *)*copy + ((char *)rr - (char *)*map));
    };

    const std::vector<resref *> all = indiskorder(map, before);

    LONGINT datlen = 0;
    err = eachresource(all, [&](resref *rr) -> OSErr {
        LONGINT n;
        if(OSErr err = datalength(map, rr, eof, &n))
            return err;
        if(datlen >= NOWHERE)
            return dskFulErr;
        B3ASSIGN(incopy(rr)->doff, datlen);
        incopy(rr)->ratr &= ~resChanged;
        datlen += sizeof(LONGINT) + n;
        return noErr;
    });
    (*copy)->resfatr &= ~(mapChanged | mapCompact);

    const LONGINT size = datlen + maplen;
    const LONGINT live = std::min<LONGINT>(before.rdatoff, before.rmapoff);
    const LONGINT place = live >= first + size ? first : std::max(eof, first + size);

    auto writemap = [&](LONGINT at) {
        (*copy)->rh.rdatoff = at;
        (*copy)->rh.rmapoff = at + datlen;
        (*copy)->rh.datlen = datlen;
        OSErr err = writeat(fn, at + datlen, maplen, (Ptr)*copy);
        return err == noErr ? flushfile(fn) : err;
    };

    if(err == noErr)
    {
        if(place != first)
            err = SetEOF(fn, place + size);
        if(err == noErr)
            err = eachresource(all, [&](resref *rr) -> OSErr {
                LONGINT n;
                if(OSErr err = datalength(map, rr, eof, &n))
                    return err;
                const LONGINT to = place + B3TOLONG(incopy(rr)->doff);
                GUEST<LONGINT> n_s = n;
                if(OSErr err = writeat(fn, to, sizeof(n_s), &n_s))
                    return err;
                if(Handle h = newdata(rr))
                {
                    const SignedByte state = HGetState(h);
                    HLock(h);
                    OSErr err = writeat(fn, to + sizeof(LONGINT), n, (Ptr)*h);
                    HSetState(h, state);
                    return err;
                }
                return copywithin(fn, (*map)->rh.rdatoff + B3TOLONG(rr->doff) + sizeof(LONGINT),
                                  to + sizeof(LONGINT), n);
            });
        if(err == noErr)
            err = writemap(place);
        if(err != noErr && place != first)
            SetEOF(fn, eof);
    }
    if(err == noErr)
        err = writehead(fn, (*copy)->rh, before);

    if(err == noErr)
    {
        eachresource(all, [&](resref *rr) -> OSErr {
            for(int k = 0; k < 3; k++)
                rr->doff[k] = incopy(rr)->doff[k];
            rr->ratr &= ~resChanged;
            return noErr;
        });
        (*map)->rh = (*copy)->rh;
        (*map)->resfatr = (*copy)->resfatr;

        bool atfirst = place == first;
        if(!atfirst && copywithin(fn, place, first, datlen) == noErr
           && writemap(first) == noErr)
        {
            before = (*map)->rh;
            if(writehead(fn, (*copy)->rh, before) == noErr)
            {
                (*map)->rh = (*copy)->rh;
                atfirst = true;
            }
        }
        if(atfirst)
            SetEOF(fn, first + size);
    }

    HSetState((Handle)map, mapstate);
    DisposeHandle((Handle)copy);
    return err;
}

void Executor::C_UpdateResFile(INTEGER rn)
{
    resmaphand map;
    fcbrec *fp;
    OSErr err;

    map = ROMlib_rntohandl(rn, (Handle *)0);
    if(!map)
    {
        ROMlib_setreserr(resFNotFound);
        return;
    }
    ROMlib_setreserr(noErr);
    /*
     * NOTE:  This implementation looks more true to what IMI-125 implies than
     *	  the one (above) it replaces.
     */
    fp = PRNTOFPERR((*map)->resfn, &err);
    if(err == noErr && ((*map)->resfatr & (mapChanged | mapCompact)))
        // What cannot be saved is not lost without a word.
        ROMlib_setreserr((fp->fcflags & fcwriteperm) ? saveresfile(map) : wrPermErr);
}

void Executor::C_WriteResource(Handle res)
{
    resmaphand map;
    typref *tr;
    resref *rr;

    ROMlib_setreserr(ROMlib_findres(res, &map, &tr, &rr));
    if(LM(ResErr) != noErr || !newdata(rr))
        return;

    /* Behind all that the file has: until the map is written too, it is what the
       file says. */
    const INTEGER fn = (*map)->resfn;
    GUEST<LONGINT> eof_s;
    if(ROMlib_setreserr(GetEOF(fn, &eof_s)) != noErr)
        return;
    const LONGINT eof = eof_s, off = eof - (*map)->rh.rdatoff;
    if(off < 0 || off >= NOWHERE)
    {
        ROMlib_setreserr(saveresfile(map));
        return;
    }

    const LONGINT n = GetHandleSize(res);
    GUEST<LONGINT> n_s = n;
    const SignedByte state = HGetState(res);
    HLock(res);
    OSErr err = SetEOF(fn, eof + sizeof(LONGINT) + n);
    if(err == noErr)
        err = writeat(fn, eof, sizeof(n_s), &n_s);
    if(err == noErr)
        err = writeat(fn, eof + sizeof(LONGINT), n, (Ptr)*res);
    HSetState(res, state);
    if(err != noErr)
        SetEOF(fn, eof);
    else
    {
        B3ASSIGN(rr->doff, off);
        rr->ratr &= ~resChanged;
        (*map)->rh.datlen = off + sizeof(LONGINT) + n;
        (*map)->resfatr |= mapChanged | mapCompact;
    }
    ROMlib_setreserr(err);
}

void Executor::C_SetResPurge(Boolean install)
{
    /* NOP */
    ROMlib_setreserr(noErr);
}
