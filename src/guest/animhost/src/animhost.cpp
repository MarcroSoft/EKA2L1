/*
 * Copyright (c) 2026 EKA2L1 Team.
 *
 * This file is part of EKA2L1 project.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Guest-side host for window server animation DLLs.
 *
 * On a phone, an ANIM DLL is loaded into the window server process, which hands
 * it raw input and a set of service interfaces. EKA2L1's window server lives in
 * the emulator, not in a guest process, so there is nowhere for such a DLL to
 * run. This process is that place: the emulated window server forwards the
 * animation traffic here, and the interfaces below forward the DLL's requests
 * back.
 */

#include <e32base.h>
#include <e32std.h>
#include <e32event.h>
#include <fbs.h>
#include <w32std.h>
#include <w32adll.h>

#include "animhostproto.h"

_LIT(KAnimHostServerName, "!EkaAnimHost");

// The SDK declares these as private, non-inline virtuals that only the real window
// server defines. Defining them here gives this binary the base classes' vtables.
void MAnimGeneralFunctions::Reserved1() const {}
void MAnimGeneralFunctions::Reserved2() const {}
void MAnimGeneralFunctions::Reserved3() const {}
void MAnimGeneralFunctionsWindowExtension::Reserved1() const {}
void MAnimGeneralFunctionsWindowExtension::Reserved2() const {}
void MAnimGeneralFunctionsWindowExtension::Reserved3() const {}
void MAnimGeneralFunctionsWindowExtension::Reserved4() const {}
void MAnimGeneralFunctionsEventExtension::Reserved1() const {}
void MAnimGeneralFunctionsEventExtension::Reserved2() const {}
void MAnimWindowFunctions::Reserved() const {}
void MAnimWindowFunctions::Reserved1() const {}
void MAnimWindowFunctions::Reserved2() const {}
void MAnimWindowFunctions::Reserved3() const {}
void MAnimFreeTimerWindowFunctions::Reserved3() const {}

class RAnimHostSession : public RSessionBase
    {
public:
    TInt Connect()
        {
        return CreateSession(KAnimHostServerName, TVersion(1, 0, 0), 4);
        }

    void Next(TDes8 &aHeader, TDes8 &aData, TRequestStatus &aStatus)
        {
        SendReceive(EAnimHostNext, TIpcArgs(&aHeader, &aData), aStatus);
        }

    TInt Reply(TInt aSerial, TInt aResult, const TDesC8 &aReplyBuf)
        {
        return SendReceive(EAnimHostReply, TIpcArgs(aSerial, aResult, &aReplyBuf));
        }

    void RawEventInterest(TInt aCount) const
        {
        SendReceive(EAnimHostRawEventInterest, TIpcArgs(aCount));
        }

    void PostRawEvent(const TRawEvent &aEvent) const
        {
        // Only key events carry a scan code; asking another kind for one is an error.
        const TInt type = aEvent.Type();
        const TBool key = (type == TRawEvent::EKeyDown) || (type == TRawEvent::EKeyUp) || (type == TRawEvent::EKeyRepeat);
        SendReceive(EAnimHostPostRawEvent, TIpcArgs(type, key ? aEvent.ScanCode() : 0));
        }

    void PostKeyEvent(const TKeyEvent &aEvent, TInt aRepeats) const
        {
        SendReceive(EAnimHostPostKeyEvent, TIpcArgs(aEvent.iCode, aEvent.iScanCode, aEvent.iModifiers, aRepeats));
        }

    void Log(const TDesC8 &aText) const
        {
        SendReceive(EAnimHostLog, TIpcArgs(&aText));
        }
    };

static RAnimHostSession TheSession;
static TInt TheRawEventInterest = 0;

/** Drops whatever does not fit, a log line is not worth a panic. */
class TLogOverflow : public TDes8Overflow
    {
public:
    void Overflow(TDes8 &) {}
    };

static void HostLog(TRefByValue<const TDesC8> aFormat, ...)
    {
    VA_LIST list;
    VA_START(list, aFormat);
    TBuf8<200> text;
    TLogOverflow ignore;
    text.AppendFormatList(aFormat, list, &ignore);
    TheSession.Log(text);
    }

class CHost;

/** Window group queries. Nothing is tracked yet, so report an empty screen. */
class TWindowExtension : public MAnimGeneralFunctionsWindowExtension
    {
public:
    TInt Screens() const { return 1; }
    TInt FocusScreens() const { return 0; }
    void SetFocusScreen(TInt) {}
    TInt WindowGroups(TInt) const { return 0; }
    TBool WindowGroupInfo(TWindowGroupInfo &, TInt, TInt) const { return EFalse; }
    TBool WindowGroupName(TPtrC &, TInt, TInt) const { return EFalse; }
    TInt SetOrdinalPosition(TInt, TInt, TInt) { return KErrNotSupported; }
    };

class TEventExtension : public MAnimGeneralFunctionsEventExtension
    {
public:
    void PostKeyEvent(const TKeyEvent &aRawEvent, TInt aRepeats) const
        {
        TheSession.PostKeyEvent(aRawEvent, aRepeats);
        }
    };

/**
 * One hosted animation, with the services the window server would give it.
 *
 * The name is not a free choice: CAnim, CWindowAnim and CSpriteAnim befriend
 * CWsAnim, which is what lets the host fill in their protected interface pointers.
 */
class CWsAnim : public CBase, public MAnimGeneralFunctions, public MAnimFreeTimerWindowFunctions
    {
public:
    CWsAnim(CHost &aHost)
        : iHost(aHost)
        , iSync(ESyncNone)
        {
        }

    ~CWsAnim();

    void ConstructL(CAnimDll &aDll, TInt aType, TBool aSprite, TBool aHasFocus, const TSize &aWindowSize, TAny *aParams);

    CAnim *Anim() { return iAnim; }
    TBool WantsRawEvents() const { return iRawEvents; }
    TBool IsWindowAnim() const { return !iSprite; }

public: // MAnimGeneralFunctions
    void Animate(TDateTime *aDateTime)
        {
        if (iAnim)
            {
            iAnim->Animate(aDateTime);
            }
        }

    void SetSync(TAnimSync aSyncMode) { iSync = aSyncMode; }
    void SetInterval(TInt) {}
    void SetNextInterval(TInt) {}

    TDateTime SystemTime() const
        {
        TTime now;
        now.HomeTime();
        return now.DateTime();
        }

    TBool FlashStateOn() const { return EFalse; }
    TAnimSync Sync() const { return iSync; }
    const CFbsScreenDevice *ScreenDevice() { return NULL; }

    CFbsBitmap *DuplicateBitmapL(TInt aHandle)
        {
        CFbsBitmap *bitmap = new (ELeave) CFbsBitmap;
        CleanupStack::PushL(bitmap);
        User::LeaveIfError(bitmap->Duplicate(aHandle));
        CleanupStack::Pop(bitmap);
        return bitmap;
        }

    CFbsFont *DuplicateFontL(TInt)
        {
        User::Leave(KErrNotSupported);
        return NULL;
        }

    void CloseFont(CFbsFont *) {}
    const RThread &Client() { return iClient; }
    void ReplyBuf(const TDesC8 &aDes);
    void ReplyBuf(const TDesC16 &aDes);

    void Panic() const
        {
        _LIT8(KPanic, "animation asked for its client to be panicked");
        TheSession.Log(KPanic);
        }

    void GetRawEvents(TBool aGetEvents) const
        {
        // The interface is const, the bookkeeping is not.
        CWsAnim *self = const_cast<CWsAnim *>(this);
        if (self->iRawEvents != aGetEvents)
            {
            self->iRawEvents = aGetEvents;
            TheRawEventInterest += aGetEvents ? 1 : -1;
            TheSession.RawEventInterest(TheRawEventInterest);
            }
        }

    void PostRawEvent(const TRawEvent &aRawEvent) const { TheSession.PostRawEvent(aRawEvent); }
    void PostKeyEvent(const TKeyEvent &aRawEvent) const { TheSession.PostKeyEvent(aRawEvent, 0); }
    const RMessagePtr2 *Message() { return &iMessage; }

    TAny *ExtendedInterface(TInt aInterface)
        {
        switch (aInterface)
            {
            case ENumberOfExtendedInterfaces:
                return reinterpret_cast<TAny *>(EInterfaceCount - 1);

            case EWindowExtensionInterface:
                return static_cast<MAnimGeneralFunctionsWindowExtension *>(&iWindowExtension);

            case EEventExtentionInterface:
                return static_cast<MAnimGeneralFunctionsEventExtension *>(&iEventExtension);

            default:
                return NULL;
            }
        }

    TInt RegisterForNotifications(TUint32) { return KErrNone; }

public: // MAnimWindowFunctions, MAnimFreeTimerWindowFunctions
    void ActivateGc() {}
    void SetRect(const TRect &) {}
    TSize WindowSize() const { return iWindowSize; }
    TBool IsHidden() { return EFalse; }
    void SetVisible(TBool) {}
    void Invalidate(const TRect &) {}

    void Parameters(TWindowInfo &aData)
        {
        aData.iScreenPos = TRect(iWindowSize);
        aData.iMode = EColor16MU;
        }

    void VisibleRegion(TRegion &aRegion)
        {
        aRegion.Clear();
        aRegion.AddRect(TRect(iWindowSize));
        }

    void DeactivateGc() {}
    void Update() {}

private:
    CHost &iHost;
    CAnim *iAnim;
    TBool iSprite;
    TBool iRawEvents;
    TAnimSync iSync;
    TSize iWindowSize;
    RThread iClient;
    RMessagePtr2 iMessage;
    TWindowExtension iWindowExtension;
    TEventExtension iEventExtension;
    };

struct TLoadedDll
    {
    RLibrary iLibrary;
    CAnimDll *iDll;
    };

/** Pumps requests from the emulator and owns everything that was loaded. */
class CHost : public CActive
    {
public:
    static CHost *NewL();
    ~CHost();

    void Issue();
    void SetReply(const TDesC8 &aDes);

private:
    CHost();
    void ConstructL();
    void RunL();
    void DoCancel() {}

    TInt DispatchL();
    TInt LoadDllL(const TDesC &aName);
    TInt CreateL();
    CWsAnim *AnimL(TInt aHandle);
    TAny *Params();

private:
    TAnimHostRequestHeader iHeader;
    TPckg<TAnimHostRequestHeader> iHeaderPckg;
    HBufC8 *iData;
    TPtr8 iDataPtr;
    HBufC8 *iReply;
    RArray<TLoadedDll> iDlls;
    RPointerArray<CWsAnim> iAnims;
    };

CWsAnim::~CWsAnim()
    {
    if (iRawEvents)
        {
        TheRawEventInterest--;
        TheSession.RawEventInterest(TheRawEventInterest);
        }

    delete iAnim;
    }

void CWsAnim::ConstructL(CAnimDll &aDll, TInt aType, TBool aSprite, TBool aHasFocus, const TSize &aWindowSize, TAny *aParams)
    {
    iSprite = aSprite;
    iWindowSize = aWindowSize;
    iAnim = aDll.CreateInstanceL(aType);

    if (!iAnim)
        {
        User::Leave(KErrArgument);
        }

    iAnim->iFunctions = this;

    if (aSprite)
        {
        CSpriteAnim *sprite = static_cast<CSpriteAnim *>(iAnim);
        sprite->iSpriteFunctions = NULL;
        sprite->ConstructL(aParams);
        }
    else
        {
        CWindowAnim *window = static_cast<CWindowAnim *>(iAnim);
        window->iWindowFunctions = this;
        window->iGc = NULL;
        window->ConstructL(aParams, aHasFocus);
        }
    }

void CWsAnim::ReplyBuf(const TDesC8 &aDes)
    {
    iHost.SetReply(aDes);
    }

void CWsAnim::ReplyBuf(const TDesC16 &aDes)
    {
    iHost.SetReply(TPtrC8(reinterpret_cast<const TUint8 *>(aDes.Ptr()), aDes.Size()));
    }

CHost::CHost()
    : CActive(EPriorityStandard)
    , iHeaderPckg(iHeader)
    , iDataPtr(NULL, 0)
    {
    }

CHost *CHost::NewL()
    {
    CHost *self = new (ELeave) CHost;
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop(self);
    return self;
    }

void CHost::ConstructL()
    {
    iData = HBufC8::NewL(KAnimHostMaxData);
    iDataPtr.Set(iData->Des());
    iReply = HBufC8::NewL(KAnimHostMaxData);
    CActiveScheduler::Add(this);
    }

CHost::~CHost()
    {
    Cancel();
    iAnims.ResetAndDestroy();

    for (TInt i = 0; i < iDlls.Count(); i++)
        {
        delete iDlls[i].iDll;
        iDlls[i].iLibrary.Close();
        }

    iDlls.Close();
    delete iData;
    delete iReply;
    }

void CHost::Issue()
    {
    iDataPtr.Zero();
    TheSession.Next(iHeaderPckg, iDataPtr, iStatus);
    SetActive();
    }

void CHost::SetReply(const TDesC8 &aDes)
    {
    TPtr8 reply(iReply->Des());
    reply.Copy(aDes.Left(reply.MaxLength()));
    }

TAny *CHost::Params()
    {
    // Heap cells are word aligned, which is what animations expect of their arguments.
    return const_cast<TUint8 *>(iDataPtr.Ptr());
    }

CWsAnim *CHost::AnimL(TInt aHandle)
    {
    if ((aHandle < 1) || (aHandle > iAnims.Count()) || !iAnims[aHandle - 1])
        {
        User::Leave(KErrBadHandle);
        }

    return iAnims[aHandle - 1];
    }

TInt CHost::LoadDllL(const TDesC &aName)
    {
    TLoadedDll entry;
    entry.iDll = NULL;

    User::LeaveIfError(entry.iLibrary.Load(aName));
    CleanupClosePushL(entry.iLibrary);

    if (entry.iLibrary.Type()[1] != KWservAnimDllUid)
        {
        User::Leave(KErrNotSupported);
        }

    TLibraryFunction factory = entry.iLibrary.Lookup(1);
    if (!factory)
        {
        User::Leave(KErrNotSupported);
        }

    // CreateCAnimDllL() leaves on failure, the caller's trap catches it.
    entry.iDll = reinterpret_cast<CAnimDll *>(factory());
    if (!entry.iDll)
        {
        User::Leave(KErrNoMemory);
        }

    CleanupStack::PushL(entry.iDll);
    User::LeaveIfError(iDlls.Append(entry));
    CleanupStack::Pop(2); // entry.iDll, entry.iLibrary

    return iDlls.Count();
    }

TInt CHost::CreateL()
    {
    if ((iHeader.iDll < 1) || (iHeader.iDll > iDlls.Count()) || !iDlls[iHeader.iDll - 1].iDll)
        {
        User::Leave(KErrBadHandle);
        }

    CWsAnim *anim = new (ELeave) CWsAnim(*this);
    CleanupStack::PushL(anim);
    anim->ConstructL(*iDlls[iHeader.iDll - 1].iDll, iHeader.iArg0, iHeader.iArg1 & EAnimCreateSprite,
        iHeader.iArg1 & EAnimCreateHasFocus, TSize(iHeader.iWindowWidth, iHeader.iWindowHeight), Params());
    User::LeaveIfError(iAnims.Append(anim));
    CleanupStack::Pop(anim);

    return iAnims.Count();
    }

TInt CHost::DispatchL()
    {
    switch (iHeader.iType)
        {
        case EAnimReqLoadDll:
            {
            TPtrC name(reinterpret_cast<const TUint16 *>(iDataPtr.Ptr()), iDataPtr.Length() / 2);
            return LoadDllL(name);
            }

        case EAnimReqFreeDll:
            // Animations may still point into the library; it stays loaded until the host exits.
            return KErrNone;

        case EAnimReqCreate:
            return CreateL();

        case EAnimReqDestroy:
            {
            CWsAnim *anim = AnimL(iHeader.iAnim);
            iAnims[iHeader.iAnim - 1] = NULL;
            delete anim;
            return KErrNone;
            }

        case EAnimReqCommand:
            AnimL(iHeader.iAnim)->Anim()->Command(iHeader.iArg0, Params());
            return KErrNone;

        case EAnimReqCommandReply:
            return AnimL(iHeader.iAnim)->Anim()->CommandReplyL(iHeader.iArg0, Params());

        case EAnimReqRawEvent:
            {
            TRawEvent event;
            event.Set(static_cast<TRawEvent::TType>(iHeader.iArg0), iHeader.iArg1);

            for (TInt i = 0; i < iAnims.Count(); i++)
                {
                CWsAnim *anim = iAnims[i];
                if (anim && anim->WantsRawEvents() && anim->Anim()->OfferRawEvent(event))
                    {
                    return 1;
                    }
                }

            return 0;
            }

        case EAnimReqFocusChanged:
            {
            CWsAnim *anim = AnimL(iHeader.iAnim);
            if (anim->IsWindowAnim())
                {
                static_cast<CWindowAnim *>(anim->Anim())->FocusChanged(iHeader.iArg0);
                }

            return KErrNone;
            }

        default:
            break;
        }

    return KErrNotSupported;
    }

void CHost::RunL()
    {
    if (iStatus.Int() != KErrNone)
        {
        // The emulator closed the channel.
        CActiveScheduler::Stop();
        return;
        }

    iReply->Des().Zero();

    TInt result = KErrNone;
    TRAPD(err, result = DispatchL());

    if (err != KErrNone)
        {
        _LIT8(KFailed, "request %d left with %d");
        HostLog(KFailed, iHeader.iType, err);
        result = err;
        }

    TheSession.Reply(iHeader.iSerial, result, *iReply);
    Issue();
    }

static void MainL()
    {
    CActiveScheduler *scheduler = new (ELeave) CActiveScheduler;
    CleanupStack::PushL(scheduler);
    CActiveScheduler::Install(scheduler);

    User::LeaveIfError(TheSession.Connect());

    // Animations draw and load bitmaps as the window server would, through its font and bitmap session.
    User::LeaveIfError(RFbsSession::Connect());

    CHost *host = CHost::NewL();
    CleanupStack::PushL(host);
    host->Issue();

    RProcess::Rendezvous(KErrNone);
    CActiveScheduler::Start();

    CleanupStack::PopAndDestroy(host);
    RFbsSession::Disconnect();
    TheSession.Close();
    CleanupStack::PopAndDestroy(scheduler);
    }

GLDEF_C TInt E32Main()
    {
    CTrapCleanup *cleanup = CTrapCleanup::New();
    if (!cleanup)
        {
        return KErrNoMemory;
        }

    TRAPD(err, MainL());
    delete cleanup;

    return err;
    }
