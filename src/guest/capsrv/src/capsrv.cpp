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
 * Stand-in for the S60 UI server process (AknCapServer).
 *
 * On a phone AknCapServer is an application that is always running. Being an
 * application it loads the system's front end processor, and software that
 * installs its own FEP counts on that: the instance inside AknCapServer is the
 * one that is there for the whole uptime, so that is where it keeps the things
 * that must exist once and for all applications. A screen reader's global
 * hotkeys are an example.
 *
 * EKA2L1 implements AknCapServer's services inside the emulator, so no such
 * process exists. This program is an application with AknCapServer's identity
 * and nothing else: it has no visible window, never takes focus, and exists so
 * that the FEP has its long-lived home.
 *
 * AknCapServer also owns the keys that mean the same thing in every
 * application. The stand-in handles the ones a phone cannot be used without:
 * the Menu key and the End key both bring the Menu forward. (A phone goes to
 * its standby screen on the End key; there is none here, so the Menu takes its
 * place.) When no Menu is running, because a single application was started on
 * its own, the keys are passed on to that application instead.
 */

#include <aknapp.h>
#include <aknappui.h>
#include <akndoc.h>
#include <apgtask.h>
#include <apgwgnam.h>
#include <coemain.h>
#include <e32property.h>
#include <eikenv.h>
#include <eikstart.h>
#include <w32std.h>

const TUid KUidAknCapServer = { 0x10207218 };
const TUid KUidMenu = { 0x101F4CD2 };

// The emulator waits for this property, in the stand-in's own category, before it
// lets the first application run. Shared with the window server in src/emu.
const TUint KUiServerUpKey = 0x454B4155;

const TInt KPollTime = 250000;

// A FEP is loaded shortly after the application is constructed. Give up waiting
// for one after this many polls.
const TInt KMaxPollsForFep = 20;

// Once the FEP is in, it gets this many polls to bring up whatever it starts.
const TInt KSettlePolls = 6;

/**
 * Reports that the UI server is up.
 *
 * A phone starts AknCapServer during boot, well before the first application,
 * and software notices the order: a FEP may start servers of its own from this
 * process, and those look at what is running to tell a fresh boot from a
 * restart of themselves. So the report waits until the FEP is in and has had a
 * moment.
 */
class CUpSignal : public CTimer
    {
public:
    static CUpSignal *NewL()
        {
        CUpSignal *self = new (ELeave) CUpSignal;
        CleanupStack::PushL(self);
        self->ConstructL();
        CleanupStack::Pop(self);
        return self;
        }

    void Start()
        {
        After(KPollTime);
        }

private:
    CUpSignal()
        : CTimer(EPriorityStandard)
        {
        CActiveScheduler::Add(this);
        }

    void RunL()
        {
        iPolls++;

        if (CCoeEnv::Static()->Fep())
            {
            iPollsWithFep++;
            }

        const TBool settled = (iPollsWithFep >= KSettlePolls);
        const TBool noFep = (iPollsWithFep == 0) && (iPolls >= KMaxPollsForFep);

        if (settled || noFep)
            {
            RProperty::Set(KUidAknCapServer, KUiServerUpKey, 1);
            return;
            }

        After(KPollTime);
        }

    TInt iPolls;
    TInt iPollsWithFep;
    };

class CCapServerAppUi : public CAknAppUi
    {
public:
    CCapServerAppUi()
        : iMenuKey(KErrNotFound)
        , iEndKey(KErrNotFound)
        , iRedKey(KErrNotFound)
        {
        }

    ~CCapServerAppUi()
        {
        RWindowGroup &group = iEikonEnv->RootWin();

        if (iMenuKey >= 0)
            {
            group.CancelCaptureKey(iMenuKey);
            }

        if (iEndKey >= 0)
            {
            group.CancelCaptureKey(iEndKey);
            }

        if (iRedKey >= 0)
            {
            group.CancelCaptureKey(iRedKey);
            }

        delete iUpSignal;
        }

    void ConstructL()
        {
        BaseConstructL(ENoAppResourceFile | ENoScreenFurniture);

        // Stay behind every real application and out of the task list. The window group keeps
        // the ordinary priority, though: this process is up before any application, and the
        // application framework does not cope with there being no ordinary window group at all.
        RWindowGroup &group = iEikonEnv->RootWin();
        group.EnableReceiptOfFocus(EFalse);
        group.SetOrdinalPosition(-1);
        HideApplicationFromFSW(ETrue);

        // The emulator's own key settings call the second application key the red key, and
        // that is what its default keyboard layout sends. Treat it as the End key too.
        iMenuKey = group.CaptureKey(EKeyApplication0, 0, 0);
        iEndKey = group.CaptureKey(EKeyNo, 0, 0);
        iRedKey = group.CaptureKey(EKeyApplication1, 0, 0);

        iUpSignal = CUpSignal::NewL();
        iUpSignal->Start();
        }

    void HandleWsEventL(const TWsEvent &aEvent, CCoeControl *aDestination)
        {
        if (aEvent.Type() == EEventKey)
            {
            const TUint code = aEvent.Key()->iCode;

            if ((code == EKeyApplication0) || (code == EKeyNo) || (code == EKeyApplication1))
                {
                if (!MenuRunning())
                    {
                    PassOn(aEvent);
                    }
                else if (aEvent.Key()->iRepeats == 0)
                    {
                    // A held key repeats; one press is one trip to the Menu.
                    ShowMenu();
                    }

                return;
                }
            }

        CAknAppUi::HandleWsEventL(aEvent, aDestination);
        }

    void HandleCommandL(TInt)
        {
        // The process lives as long as the session does.
        }

private:
    TBool MenuRunning()
        {
        TApaTaskList tasks(iEikonEnv->WsSession());
        return tasks.FindApp(KUidMenu).Exists();
        }

    void ShowMenu()
        {
        TApaTaskList tasks(iEikonEnv->WsSession());
        TApaTask menu = tasks.FindApp(KUidMenu);

        if (menu.Exists())
            {
            menu.BringToForeground();
            }
        }

    /** Give a captured key to the application it would have gone to. */
    void PassOn(const TWsEvent &aEvent)
        {
        RWsSession &session = iEikonEnv->WsSession();
        const TInt focused = session.GetFocusWindowGroup();

        if ((focused > 0) && (focused != iEikonEnv->RootWin().Identifier()))
            {
            session.SendEventToWindowGroup(focused, aEvent);
            }
        }

    TInt32 iMenuKey;
    TInt32 iEndKey;
    TInt32 iRedKey;
    CUpSignal *iUpSignal;
    };

class CCapServerDocument : public CAknDocument
    {
public:
    CCapServerDocument(CEikApplication &aApp)
        : CAknDocument(aApp)
        {
        }

    CEikAppUi *CreateAppUiL()
        {
        return new (ELeave) CCapServerAppUi;
        }
    };

class CCapServerApplication : public CAknApplication
    {
public:
    TUid AppDllUid() const
        {
        return KUidAknCapServer;
        }

    CApaDocument *CreateDocumentL()
        {
        return new (ELeave) CCapServerDocument(*this);
        }
    };

LOCAL_C CApaApplication *NewApplication()
    {
    return new CCapServerApplication;
    }

GLDEF_C TInt E32Main()
    {
    return EikStart::RunApplication(NewApplication);
    }
