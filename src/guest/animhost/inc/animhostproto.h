/*
 * Copyright (c) 2026 EKA2L1 Team.
 *
 * This file is part of EKA2L1 project.
 *
 * Wire protocol between the guest ANIM DLL host process and the emulator's
 * "!EkaAnimHost" server. The emulator keeps a mirror of this in
 * services/window/anim_host.h; change both together.
 */

#ifndef ANIMHOSTPROTO_H_
#define ANIMHOSTPROTO_H_

#include <e32def.h>

/* Functions the host process calls on the emulator. */
enum TAnimHostFunction
    {
    /* (TDes8 header, TDes8 data), asynchronous: wait for the next request. */
    EAnimHostNext = 0,
    /* (TInt serial, TInt result, TDesC8 replyBuf): answer the request just handled. */
    EAnimHostReply = 1,
    /* (TInt count): number of animations currently asking for raw events. */
    EAnimHostRawEventInterest = 2,
    /* (TInt type, TInt scanCode): MAnimGeneralFunctions::PostRawEvent. */
    EAnimHostPostRawEvent = 3,
    /* (TUint code, TInt scanCode, TUint modifiers, TInt repeats): MAnimGeneralFunctions::PostKeyEvent. */
    EAnimHostPostKeyEvent = 4,
    /* (TDesC8 text): write a line to the emulator log. */
    EAnimHostLog = 5
    };

/* Requests the emulator hands to the host process. */
enum TAnimHostRequest
    {
    /* data: DLL name (UTF-16). Result: DLL handle (> 0) or an error. */
    EAnimReqLoadDll = 1,
    /* iDll. */
    EAnimReqFreeDll = 2,
    /* iDll, iArg0: type, iArg1: TAnimHostCreateFlags, data: construct params. Result: anim handle (> 0). */
    EAnimReqCreate = 3,
    /* iAnim. */
    EAnimReqDestroy = 4,
    /* iAnim, iArg0: opcode, data: arguments. */
    EAnimReqCommand = 5,
    /* iAnim, iArg0: opcode, data: arguments. Result: CommandReplyL's return value. */
    EAnimReqCommandReply = 6,
    /* iArg0: TRawEvent::TType, iArg1: scan code. Result: 1 when an animation consumed the event. */
    EAnimReqRawEvent = 7,
    /* iAnim, iArg0: new focus state. */
    EAnimReqFocusChanged = 8
    };

enum TAnimHostCreateFlags
    {
    EAnimCreateSprite = 1,
    EAnimCreateHasFocus = 2
    };

struct TAnimHostRequestHeader
    {
    TInt iSerial;
    TInt iType;
    TInt iDll;
    TInt iAnim;
    TInt iArg0;
    TInt iArg1;
    TInt iDataLength;
    TInt iWindowWidth;
    TInt iWindowHeight;
    };

const TInt KAnimHostMaxData = 0x4000;

#endif
