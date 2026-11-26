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
 * Guest-side host for the Open Font rasterizer plug-ins of installed software.
 *
 * On a phone the font and bitmap server loads every rasterizer plug-in when it
 * starts, which is early in the boot. Software that has to come up with the
 * phone uses that: it installs a plug-in that draws no fonts at all and starts
 * the software's own boot program from its constructor. Screen readers do it.
 *
 * EKA2L1 implements the font and bitmap server inside the emulator, so nothing
 * loads these plug-ins. This program does, once, when the emulated phone has
 * come up. Only plug-ins that were installed are loaded: the ones in ROM are
 * real rasterizers, and the emulator draws fonts by itself.
 *
 * The plug-ins stay loaded for as long as the phone is up, as they do in the
 * font and bitmap server, so the program never exits by itself.
 */

#include <e32base.h>
#include <e32std.h>
#include <ecom/ecom.h>
#include <f32file.h>

const TUid KUidRasterizerInterface = { 0x101F7F5D };

// The command line names the plug-ins to leave out: their implementation UIDs in
// hexadecimal, separated by spaces. The emulator's user can have more than one
// piece of software installed that wants the phone for itself, and says there
// which one may start.
LOCAL_C void ReadLeftOutL(RArray<TUid> &aLeftOut)
    {
    HBufC *commandLine = HBufC::NewLC(User::CommandLineLength());
    TPtr commandLineDes = commandLine->Des();
    User::CommandLine(commandLineDes);

    TLex lex(*commandLine);

    for (;;)
        {
        lex.SkipSpace();

        if (lex.Eos())
            {
            break;
            }

        TUint32 uid = 0;

        if (lex.Val(uid, EHex) != KErrNone)
            {
            // Not a number. Step over the word, there is nothing to learn from it.
            lex.SkipCharacters();
            continue;
            }

        aLeftOut.AppendL(TUid::Uid(uid));
        }

    CleanupStack::PopAndDestroy(commandLine);
    }

LOCAL_C void LoadInstalledRasterizersL()
    {
    RArray<TUid> leftOut;
    CleanupClosePushL(leftOut);
    ReadLeftOutL(leftOut);

    RImplInfoPtrArray rasterizers;
    REComSession::ListImplementationsL(KUidRasterizerInterface, rasterizers);

    for (TInt i = 0; i < rasterizers.Count(); i++)
        {
        const CImplementationInformation &info = *rasterizers[i];

        if (info.RomBased() || (info.Drive() == EDriveZ))
            {
            continue;
            }

        if (leftOut.Find(info.ImplementationUid()) != KErrNotFound)
            {
            continue;
            }

        // One that fails to load must not keep the others from loading.
        TUid destructorKey;
        TAny *rasterizer = NULL;
        TRAPD(ignored, rasterizer = REComSession::CreateImplementationL(info.ImplementationUid(), destructorKey));
        (void)rasterizer;
        }

    rasterizers.ResetAndDestroy();
    CleanupStack::PopAndDestroy(&leftOut);
    }

LOCAL_C void MainL()
    {
    CActiveScheduler *scheduler = new (ELeave) CActiveScheduler;
    CleanupStack::PushL(scheduler);
    CActiveScheduler::Install(scheduler);

    LoadInstalledRasterizersL();

    // A plug-in may have left active objects behind. Serve them, for good.
    CActiveScheduler::Start();

    CleanupStack::PopAndDestroy(scheduler);
    }

GLDEF_C TInt E32Main()
    {
    CTrapCleanup *cleanup = CTrapCleanup::New();

    if (!cleanup)
        {
        return KErrNoMemory;
        }

    TRAPD(error, MainL());

    delete cleanup;
    return error;
    }
