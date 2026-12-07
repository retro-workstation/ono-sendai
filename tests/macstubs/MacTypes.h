/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 Frank Meiners
 *
 * This file is part of Ono-Sendai, a Nikon NEF viewer for classic Mac OS.
 * Ono-Sendai is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 2 of the License, or (at your option) any later
 * version. It comes WITHOUT ANY WARRANTY; see the file COPYING for details.
 */
/*
 * Minimal stand-in for Apple's Universal Interfaces 3.x, ONLY for a
 * gcc syntax/type check of the Mac sources on a modern machine
 * (`make mac-check`). Signatures follow UI 3.4. Never link against it.
 */
#ifndef STUB_MACTYPES_H
#define STUB_MACTYPES_H
#include <stddef.h>
#define TARGET_CPU_PPC 1
#define pascal
typedef unsigned char Boolean; enum { false = 0, true = 1 };
typedef signed char SInt8; typedef unsigned char UInt8;
typedef short SInt16; typedef unsigned short UInt16;
typedef int SInt32; typedef unsigned int UInt32;
typedef SInt16 OSErr; typedef SInt32 OSStatus; typedef SInt32 Size;
typedef char *Ptr; typedef Ptr *Handle; typedef UInt32 FourCharCode, OSType, ResType, DescType, AEKeyword;
typedef unsigned char Str255[256], Str63[64], Str31[32];
typedef unsigned char *StringPtr; typedef const unsigned char *ConstStr255Param;
typedef struct Point { short v, h; } Point;
typedef struct Rect { short top, left, bottom, right; } Rect;
typedef struct BitMap { Ptr baseAddr; short rowBytes; Rect bounds; } BitMap;
typedef struct GrafPort { short device; BitMap portBits; Rect portRect; } GrafPort, *GrafPtr;
typedef GrafPtr WindowPtr;
typedef struct WindowRecord { GrafPort port; short windowKind; Boolean visible;
    struct WindowRecord *nextWindow; long refCon; } WindowRecord, *WindowPeek;
typedef struct QDGlobals { char privates[76]; long randSeed; BitMap screenBits; GrafPtr thePort; } QDGlobals;
typedef struct MenuInfo { short menuID; } MenuInfo, *MenuPtr, **MenuHandle;
typedef struct EventRecord { UInt16 what; UInt32 message; UInt32 when; Point where; UInt16 modifiers; } EventRecord;
typedef struct FSSpec { short vRefNum; long parID; Str63 name; } FSSpec;
typedef struct HFileInfo { StringPtr ioNamePtr; short ioVRefNum; SInt8 ioFlAttrib; } HFileInfo;
typedef union CInfoPBRec { HFileInfo hFileInfo; } CInfoPBRec, *CInfoPBPtr;
typedef struct StandardFileReply { Boolean sfGood; Boolean sfReplacing; OSType sfType; FSSpec sfFile; } StandardFileReply;
typedef OSType SFTypeList[4]; typedef const OSType *ConstSFTypeListPtr;
typedef pascal Boolean (*FileFilterProcPtr)(CInfoPBPtr pb); typedef FileFilterProcPtr FileFilterUPP;
typedef struct AEDesc { DescType descriptorType; Handle dataHandle; } AEDesc;
typedef AEDesc AEDescList, AppleEvent, AERecord;
typedef pascal OSErr (*AEEventHandlerProcPtr)(const AppleEvent *theAppleEvent, AppleEvent *reply, long handlerRefcon);
typedef AEEventHandlerProcPtr AEEventHandlerUPP;
typedef void *NavCallBackUserData; typedef SInt16 NavFilterModes;
typedef struct NavFileOrFolderInfo { UInt16 version; Boolean isFolder; Boolean visible; } NavFileOrFolderInfo;
typedef pascal Boolean (*NavObjectFilterProcPtr)(AEDesc *theItem, void *info, NavCallBackUserData callBackUD, NavFilterModes filterMode);
typedef NavObjectFilterProcPtr NavObjectFilterUPP;
typedef void *NavEventUPP, *NavPreviewUPP, *NavTypeListHandle;
typedef struct NavDialogOptions { UInt16 version; UInt32 dialogOptionFlags; Point location;
    Str255 clientName; Str255 windowTitle; Str255 actionButtonLabel; Str255 cancelButtonLabel; } NavDialogOptions;
typedef struct NavReplyRecord { UInt16 version; Boolean validRecord; Boolean replacing; AEDescList selection; } NavReplyRecord;
typedef struct AlertStdAlertParamRec AlertStdAlertParamRec; typedef SInt16 AlertType;

enum { noErr = 0, memFullErr = -108, everyEvent = -1, applFont = 1, normal = 0, bold = 1, italic = 2,
  userKind = 8, documentProc = 0, fsFromStart = 1, fsRdPerm = 1,
  inMenuBar = 1, inSysWindow = 2, inContent = 3, inDrag = 4, inGoAway = 6,
  mouseDown = 1, keyDown = 3, autoKey = 5, updateEvt = 6, osEvt = 15, kHighLevelEvent = 23,
  charCodeMask = 0xFF, cmdKey = 0x0100, suspendResumeMessage = 1, resumeFlag = 1,
  gestaltAppleEventsPresent = 0, gestaltAppearanceExists = 0, kAlertNoteAlert = 1,
  kNavNoTypePopup = 0x10, kNavAllowMultipleFiles = 0x80 };
#define gestaltAppleEventsAttr 'evnt'
#define gestaltAppearanceAttr 'appr'
#define typeFSS 'fss '
#define typeAEList 'list'
#define keyDirectObject '----'
#define kCoreEventClass 'aevt'
#define kAEOpenApplication 'oapp'
#define kAEOpenDocuments 'odoc'
#define kAEQuitApplication 'quit'
#define kUnresolvedCFragSymbolAddress 0
#define HiWord(x) ((short)((long)(x) >> 16))
#define LoWord(x) ((short)(x))

/* Memory / Toolbox utilities */
void MaxApplZone(void); void MoreMasters(void); Ptr NewPtrClear(Size); void DisposePtr(Ptr);
void BlockMoveData(const void *src, void *dst, Size n);
Boolean EqualString(ConstStr255Param a, ConstStr255Param b, Boolean caseSens, Boolean diacSens);
void SysBeep(short); OSErr Gestalt(OSType, long *);
/* QuickDraw / Fonts */
void InitGraf(void *globalPtr); void InitFonts(void); void SetPort(GrafPtr); void GetPort(GrafPtr *);
void TextFont(short); void TextSize(short); void TextFace(short); void MoveTo(short, short);
void DrawText(const void *textBuf, short firstByte, short byteCount); void EraseRect(const Rect *);
void SetRect(Rect *, short, short, short, short); void OffsetRect(Rect *, short, short); void InitCursor(void);
/* Windows */
void InitWindows(void); WindowPtr NewCWindow(void *storage, const Rect *bounds, ConstStr255Param title,
  Boolean visible, short procID, WindowPtr behind, Boolean goAwayFlag, long refCon);
void DisposeWindow(WindowPtr); WindowPtr FrontWindow(void); void SelectWindow(WindowPtr);
long GetWRefCon(WindowPtr); void SetWRefCon(WindowPtr, long); short FindWindow(Point, WindowPtr *);
void DragWindow(WindowPtr, Point, const Rect *); Boolean TrackGoAway(WindowPtr, Point);
void BeginUpdate(WindowPtr); void EndUpdate(WindowPtr);
/* Menus */
void InitMenus(void); MenuHandle NewMenu(short, ConstStr255Param); void AppendMenu(MenuHandle, ConstStr255Param);
void SetMenuItemText(MenuHandle, short, ConstStr255Param); void GetMenuItemText(MenuHandle, short, Str255);
void AppendResMenu(MenuHandle, ResType); void InsertMenu(MenuHandle, short); void DrawMenuBar(void);
void EnableItem(MenuHandle, short); void DisableItem(MenuHandle, short); long MenuSelect(Point);
long MenuKey(short ch); void HiliteMenu(short);
/* TextEdit / Dialogs / Events / Desk accessories */
void TEInit(void); void InitDialogs(void *); OSErr StandardAlert(AlertType, ConstStr255Param, ConstStr255Param,
  const AlertStdAlertParamRec *, SInt16 *);
void FlushEvents(short, short); Boolean WaitNextEvent(short, EventRecord *, UInt32, void *);
void SystemClick(const EventRecord *, WindowPtr); Boolean SystemEdit(short);
short OpenDeskAcc(ConstStr255Param); void CloseDeskAcc(short);
/* Files */
OSErr FSpOpenDF(const FSSpec *, SInt8, short *); OSErr FSClose(short); OSErr GetEOF(short, long *);
OSErr SetFPos(short, short, long); OSErr FSRead(short, long *, void *);
/* Standard File */
FileFilterUPP NewFileFilterUPP(FileFilterProcPtr); void DisposeFileFilterUPP(FileFilterUPP);
void StandardGetFile(FileFilterUPP, short, ConstSFTypeListPtr, StandardFileReply *);
/* Apple Events */
AEEventHandlerUPP NewAEEventHandlerUPP(AEEventHandlerProcPtr);
OSErr AEInstallEventHandler(UInt32, UInt32, AEEventHandlerUPP, UInt32, Boolean);
OSErr AEProcessAppleEvent(const EventRecord *); OSErr AEGetParamDesc(const AppleEvent *, AEKeyword, DescType, AEDesc *);
OSErr AECountItems(const AEDescList *, long *); OSErr AEDisposeDesc(AEDesc *);
OSErr AEGetNthPtr(const AEDescList *, long, DescType, AEKeyword *, DescType *, void *, Size, Size *);
/* Navigation Services */
Boolean NavServicesAvailable(void); OSErr NavGetDefaultDialogOptions(NavDialogOptions *);
OSErr NavGetFile(AEDesc *, NavReplyRecord *, NavDialogOptions *, NavEventUPP, NavPreviewUPP,
  NavObjectFilterUPP, NavTypeListHandle, NavCallBackUserData);
OSErr NavDisposeReply(NavReplyRecord *);
NavObjectFilterUPP NewNavObjectFilterUPP(NavObjectFilterProcPtr); void DisposeNavObjectFilterUPP(NavObjectFilterUPP);
extern QDGlobals qd;
#endif
