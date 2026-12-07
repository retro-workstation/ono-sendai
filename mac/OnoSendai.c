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
 * OnoSendai.c - Ono-Sendai NEF viewer for classic Mac OS
 * Milestone 2: application shell.  Milestone 4: view menu, window
 * growing/zooming, scroll bars, arrow keys (see NefDoc.c).
 *
 *   - Toolbox initialisation, menu bar, WaitNextEvent loop
 *   - Apple Events: open application, open documents (drag & drop), quit
 *   - Open dialog: Navigation Services (Mac OS 8.5+), filtered to *.NEF;
 *     falls back to Standard File (System 7) when Nav Services is missing
 *   - Document windows: see NefDoc.c
 *   - Folder window with thumbnails: see Browser.c
 *   - Floating info palette: see InfoPal.c
 *   - Floating develop palette: see DevPal.c
 *
 * Classic Toolbox (InterfaceLib), not Carbon. Pure ASCII source.
 */
#include <string.h>

#include <MacTypes.h>
#include <Quickdraw.h>
#include <Fonts.h>
#include <Windows.h>
#include <Menus.h>
#include <TextEdit.h>
#include <Dialogs.h>
#include <Events.h>
#include <Devices.h>
#include <ToolUtils.h>
#include <Memory.h>
#include <Gestalt.h>
#include <AppleEvents.h>
#include <Navigation.h>
#include <StandardFile.h>
#include <CodeFragments.h>
#include <Sound.h>
#include <TextUtils.h>

#include "OnoSendai.h"
#include "NefDoc.h"
#include "Browser.h"
#include "InfoPal.h"
#include "DevPal.h"

/* qd (QDGlobals) is provided by the Retro68 runtime */

/* ---- menus ---------------------------------------------------------- */

enum { mApple = 128, mFile = 129, mEdit = 130, mView = 131, mDevelop = 132 };
enum { iAbout = 1 };
enum { iOpen = 1, iBrowse = 2, iClose = 3, iSave = 5, iSaveSmall = 6, iSaveTiff = 7, iSaveTiffFull = 8, iQuit = 10 };
enum { iUndo = 1, iCut = 3, iCopy = 4, iPaste = 5, iClear = 6 };
enum { iFit = 1, iZoom14 = 3, iZoom12 = 4, iZoom11 = 5, iShowInfo = 7, iShowDevelop = 8 };
enum { iDevelop = 1, iCamPreview = 2, iWBFirst = 4, iBrightFirst = 8, iContrastFirst = 14 };
static const short kBrightValues[5] = { 50, 71, 100, 141, 200 };   /* percent: -1 ... +1 EV */

static MenuHandle gAppleMenu, gFileMenu, gEditMenu, gViewMenu, gDevelopMenu;
static Boolean    gDone = false;
static Boolean    gHasAppleEvents = false;
static Boolean    gHasNavServices = false;
static Boolean    gHasAppearance  = false;
static Boolean    gHasFloating    = false;
static WindowPtr  gMenuFront = (WindowPtr)-1L;   /* front window the menus were set for */

/* ---- small helpers -------------------------------------------------- */

/* the front picture or folder window: the info palette floats above them
   and is never the one meant by Close, Save or the View menu */
static WindowPtr FrontDoc(void)
{
    return FrontNonFloatingWindow();
}

void CToPStr(const char *src, Str255 dst)
{
    size_t n = strlen(src);
    if (n > 255) n = 255;
    dst[0] = (unsigned char)n;
    BlockMoveData(src, dst + 1, (long)n);
}

void ShowMessage(const char *message, const char *explanation)
{
    Str255 a, b;
    SInt16 hit;

    CToPStr(message, a);
    CToPStr(explanation ? explanation : "", b);
    InitCursor();
    if (gHasAppearance)
        StandardAlert(kAlertNoteAlert, a, b, NULL, &hit);
    else
        SysBeep(10);            /* System 7 without Appearance: M6 adds an ALRT */
}

Boolean AppHasNavServices(void)
{
    return gHasNavServices;
}

Boolean AppHasFloatingWindows(void)
{
    return gHasFloating;
}

static Boolean HasNameSuffixNEF(ConstStr255Param name)
{
    short n = name[0];
    if (n < 4) return false;
    return name[n - 3] == '.' &&
           (name[n - 2] == 'N' || name[n - 2] == 'n') &&
           (name[n - 1] == 'E' || name[n - 1] == 'e') &&
           (name[n]     == 'F' || name[n]     == 'f');
}

/* ---- initialisation ------------------------------------------------- */

static void InitToolbox(void)
{
    short i;
    long  resp;

    MaxApplZone();
    for (i = 0; i < 4; i++) MoreMasters();
    InitGraf(&qd.thePort);
    InitFonts();
    /* Mac OS 8.6 and later: InitFloatingWindows initialises the Window
       Manager IN PLACE OF InitWindows and keeps floating windows (the
       palettes) above the picture windows. Calling it after InitWindows
       has no effect: the palettes then act like ordinary windows. */
    gHasFloating = Gestalt(gestaltWindowMgrAttr, &resp) == noErr &&
                   (resp & (1L << gestaltHasFloatingWindows)) != 0 &&
                   InitFloatingWindows() == noErr;
    if (!gHasFloating) InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    FlushEvents(everyEvent, 0);
    InitCursor();

    gHasAppleEvents = Gestalt(gestaltAppleEventsAttr, &resp) == noErr &&
                      (resp & (1L << gestaltAppleEventsPresent)) != 0;
    gHasAppearance  = Gestalt(gestaltAppearanceAttr, &resp) == noErr &&
                      (resp & (1L << gestaltAppearanceExists)) != 0;
#if TARGET_CPU_PPC
    /* Universal Interfaces macro: checks the (weak) NavigationLib symbol itself */
    gHasNavServices = NavServicesAvailable();
#else
    gHasNavServices = false;    /* 68k build (M6) uses Standard File */
#endif
}

static void SetUpMenus(void)
{
    static unsigned char appleTitle[] = { 1, 0x14 };   /* apple symbol */
    Str255 s;

    gAppleMenu = NewMenu(mApple, appleTitle);
    CToPStr("x", s);                       /* placeholder: AppendMenu parses */
    AppendMenu(gAppleMenu, s);             /* metacharacters, SetMenuItemText */
    CToPStr("About Ono-Sendai\311", s);  /* does not                        */
    SetMenuItemText(gAppleMenu, iAbout, s);
    CToPStr("(-", s);
    AppendMenu(gAppleMenu, s);
    AppendResMenu(gAppleMenu, 'DRVR');
    InsertMenu(gAppleMenu, 0);

    CToPStr("File", s);
    gFileMenu = NewMenu(mFile, s);
    CToPStr("Open\311/O;Browse Folder\311/B;Close/W;(-;Save JPEG\311/S;Save JPEG for Mac OS 9\311;Save RAW as TIFF\311/T;Save RAW as Full-Size TIFF\311;(-;Quit/Q", s);
    AppendMenu(gFileMenu, s);
    InsertMenu(gFileMenu, 0);

    CToPStr("Edit", s);
    gEditMenu = NewMenu(mEdit, s);
    CToPStr("Undo/Z;(-;Cut/X;Copy/C;Paste/V;Clear", s);
    AppendMenu(gEditMenu, s);
    InsertMenu(gEditMenu, 0);

    CToPStr("View", s);
    gViewMenu = NewMenu(mView, s);
    CToPStr("Fit to Window/0;(-;1:4;1:2;1:1/1;(-;Show Info/I;Show Develop Palette/D", s);
    AppendMenu(gViewMenu, s);
    InsertMenu(gViewMenu, 0);

    CToPStr("Develop", s);
    gDevelopMenu = NewMenu(mDevelop, s);
    CToPStr("Develop RAW/R;Show Camera Preview/E;(-;White Balance: Camera;White Balance: Daylight;White Balance: Auto", s);
    AppendMenu(gDevelopMenu, s);
    CToPStr("(-;Brightness -1 EV;Brightness -0.5 EV;Brightness Normal;Brightness +0.5 EV;Brightness +1 EV", s);
    AppendMenu(gDevelopMenu, s);
    CToPStr("(-;Contrast: Linear;Contrast: Medium;Contrast: Strong", s);
    AppendMenu(gDevelopMenu, s);
    InsertMenu(gDevelopMenu, 0);

    DrawMenuBar();
}

/* ---- open dialog ---------------------------------------------------- */

#if TARGET_CPU_PPC
static pascal Boolean NavFilterNEF(AEDesc *item, void *info,
                                   NavCallBackUserData userData,
                                   NavFilterModes filterMode)
{
    NavFileOrFolderInfo *fi = (NavFileOrFolderInfo *)info;
    FSSpec spec;

    (void)userData; (void)filterMode;
    if (item->descriptorType != typeFSS) return true;   /* volumes etc. */
    if (fi->isFolder) return true;
    BlockMoveData(*item->dataHandle, &spec, sizeof(FSSpec));
    return HasNameSuffixNEF(spec.name);
}

static void OpenWithNavServices(void)
{
    NavDialogOptions   opts;
    NavReplyRecord     reply;
    NavObjectFilterUPP filter = NewNavObjectFilterUPP(NavFilterNEF);
    long  count, k;
    OSErr err;

    NavGetDefaultDialogOptions(&opts);
    opts.dialogOptionFlags |= kNavNoTypePopup | kNavAllowMultipleFiles;
    opts.dialogOptionFlags &= ~kNavAllowPreviews;    /* QuickTime has no preview for NEFs */
    CToPStr("Ono-Sendai", opts.clientName);
    CToPStr("Open NEF File", opts.windowTitle);

    err = NavGetFile(NULL, &reply, &opts, NULL, NULL, filter, NULL, 0);
    if (err == noErr && reply.validRecord) {
        if (AECountItems(&reply.selection, &count) == noErr) {
            for (k = 1; k <= count; k++) {
                AEKeyword key;
                DescType  type;
                Size      size;
                FSSpec    spec;
                if (AEGetNthPtr(&reply.selection, k, typeFSS, &key, &type,
                                &spec, sizeof spec, &size) == noErr)
                    NefDoc_Open(&spec);
            }
        }
        NavDisposeReply(&reply);
    }
    DisposeNavObjectFilterUPP(filter);
}
#endif

/* Standard File filter: return true to HIDE a file */
static pascal Boolean SFFilterNEF(CInfoPBPtr pb)
{
    return !HasNameSuffixNEF(pb->hFileInfo.ioNamePtr);
}

static void OpenWithStandardFile(void)
{
    StandardFileReply reply;
    FileFilterUPP filter = NewFileFilterUPP(SFFilterNEF);

    StandardGetFile(filter, -1, NULL, &reply);
    if (reply.sfGood) NefDoc_Open(&reply.sfFile);
    DisposeFileFilterUPP(filter);
}

static void DoOpen(void)
{
#if TARGET_CPU_PPC
    if (gHasNavServices) { OpenWithNavServices(); return; }
#endif
    OpenWithStandardFile();
}

/* ---- folder window ------------------------------------------------- */

/* the directory ID of a folder given as an FSSpec; false if it is no folder */
static Boolean FolderDirID(const FSSpec *spec, long *dirID)
{
    CInfoPBRec pb;
    Str255     name;

    memset(&pb, 0, sizeof pb);
    BlockMoveData(spec->name, name, spec->name[0] + 1);
    pb.dirInfo.ioNamePtr   = name;
    pb.dirInfo.ioVRefNum   = spec->vRefNum;
    pb.dirInfo.ioDrDirID   = spec->parID;
    pb.dirInfo.ioFDirIndex = 0;
    if (PBGetCatInfoSync(&pb) != noErr) return false;
    if (!(pb.dirInfo.ioFlAttrib & ioDirMask)) return false;
    *dirID = pb.dirInfo.ioDrDirID;
    return true;
}

#if TARGET_CPU_PPC
static void ChooseFolderWithNavServices(void)
{
    NavDialogOptions opts;
    NavReplyRecord   reply;
    AEKeyword        key;
    DescType         type;
    Size             size;
    FSSpec           spec;
    long             dirID;

    NavGetDefaultDialogOptions(&opts);
    CToPStr("Ono-Sendai", opts.clientName);
    CToPStr("Browse Folder", opts.windowTitle);
    CToPStr("Choose the folder with your NEF files.", opts.message);
    if (NavChooseFolder(NULL, &reply, &opts, NULL, NULL, NULL) != noErr) return;
    if (reply.validRecord &&
        AEGetNthPtr(&reply.selection, 1, typeFSS, &key, &type, &spec, sizeof spec, &size) == noErr &&
        FolderDirID(&spec, &dirID))
        Browser_OpenFolder(spec.vRefNum, dirID);
    NavDisposeReply(&reply);
}
#endif

/* Browse Folder: the folder of the picture in front, otherwise ask for one.
   Without Navigation Services the user picks any NEF file of the folder. */
static void DoBrowse(void)
{
    FSSpec spec;

    if (NefDoc_GetSpec(FrontDoc(), &spec)) {
        Browser_OpenFolder(spec.vRefNum, spec.parID);
        return;
    }
#if TARGET_CPU_PPC
    if (gHasNavServices) { ChooseFolderWithNavServices(); return; }
#endif
    {
        StandardFileReply reply;
        FileFilterUPP filter = NewFileFilterUPP(SFFilterNEF);

        StandardGetFile(filter, -1, NULL, &reply);
        if (reply.sfGood) Browser_OpenFolder(reply.sfFile.vRefNum, reply.sfFile.parID);
        DisposeFileFilterUPP(filter);
    }
}

/* ---- Apple Events ---------------------------------------------------- */

static pascal OSErr HandleOpenApp(const AppleEvent *ev, AppleEvent *reply, long refcon)
{
    (void)ev; (void)reply; (void)refcon;
    return noErr;               /* nothing to do: just show the menu bar */
}

static pascal OSErr HandleOpenDocs(const AppleEvent *ev, AppleEvent *reply, long refcon)
{
    AEDescList list;
    long  count, k;
    OSErr err;

    (void)reply; (void)refcon;
    err = AEGetParamDesc(ev, keyDirectObject, typeAEList, &list);
    if (err != noErr) return err;
    err = AECountItems(&list, &count);
    for (k = 1; err == noErr && k <= count; k++) {
        AEKeyword key;
        DescType  type;
        Size      size;
        FSSpec    spec;
        long      dirID;
        if (AEGetNthPtr(&list, k, typeFSS, &key, &type, &spec, sizeof spec, &size) == noErr) {
            if (FolderDirID(&spec, &dirID)) Browser_OpenFolder(spec.vRefNum, dirID);
            else NefDoc_Open(&spec);
        }
    }
    AEDisposeDesc(&list);
    return noErr;
}

static pascal OSErr HandleQuit(const AppleEvent *ev, AppleEvent *reply, long refcon)
{
    (void)ev; (void)reply; (void)refcon;
    gDone = true;
    return noErr;
}

static void InstallAppleEvents(void)
{
    if (!gHasAppleEvents) return;
    AEInstallEventHandler(kCoreEventClass, kAEOpenApplication,
                          NewAEEventHandlerUPP(HandleOpenApp), 0, false);
    AEInstallEventHandler(kCoreEventClass, kAEOpenDocuments,
                          NewAEEventHandlerUPP(HandleOpenDocs), 0, false);
    AEInstallEventHandler(kCoreEventClass, kAEQuitApplication,
                          NewAEEventHandlerUPP(HandleQuit), 0, false);
}

/* ---- menu handling ---------------------------------------------------- */

static Boolean IsDAWindow(WindowPtr w)
{
    return w != NULL && ((WindowPeek)w)->windowKind < 0;
}

static void CloseAnyWindow(WindowPtr w)
{
    if (w == NULL) return;
    if (IsDAWindow(w)) CloseDeskAcc(((WindowPeek)w)->windowKind);
    else if (NefDoc_IsDocWindow(w)) NefDoc_Close(w);
    else if (Browser_IsWindow(w)) Browser_Close(w);
    else if (InfoPal_IsWindow(w)) InfoPal_Toggle();
    else if (DevPal_IsWindow(w)) DevPal_Toggle();
}

static void AdjustMenus(void)
{
    WindowPtr front = FrontDoc();

    Str255    s;

    if (front != NULL) EnableItem(gFileMenu, iClose); else DisableItem(gFileMenu, iClose);
    CToPStr(NefDoc_IsDocWindow(front) ? "Browse This Folder" : "Browse Folder\311", s);
    SetMenuItemText(gFileMenu, iBrowse, s);
    {
        short i;
        for (i = iSave; i <= iSaveTiffFull; i++)
            if (NefDoc_CanSave(front)) EnableItem(gFileMenu, i); else DisableItem(gFileMenu, i);
    }
    if (IsDAWindow(front)) EnableItem(gEditMenu, 0); else DisableItem(gEditMenu, 0);
    EnableItem(gViewMenu, 0);           /* Show Info works without a picture */
    CToPStr(InfoPal_IsShown() ? "Hide Info" : "Show Info", s);
    SetMenuItemText(gViewMenu, iShowInfo, s);
    CToPStr(DevPal_IsShown() ? "Hide Develop Palette" : "Show Develop Palette", s);
    SetMenuItemText(gViewMenu, iShowDevelop, s);
    if (NefDoc_GetZoom(front) >= 0 && NefDoc_CanSave(front)) {
        short z = NefDoc_GetZoom(front);
        Boolean raw = z == kZoomRaw;
        if (raw) z = NefDoc_Get(front)->rawView;   /* scale of the developed picture */
        EnableItem(gViewMenu, iFit);
        EnableItem(gViewMenu, iZoom14);
        EnableItem(gViewMenu, iZoom12);
        if (raw) DisableItem(gViewMenu, iZoom11);  /* developed at half size */
        else     EnableItem(gViewMenu, iZoom11);
        CheckItem(gViewMenu, iFit,    z == kZoomFit);
        CheckItem(gViewMenu, iZoom14, z == kZoom14);
        CheckItem(gViewMenu, iZoom12, z == kZoom12);
        CheckItem(gViewMenu, iZoom11, z == kZoom11);
        EnableItem(gDevelopMenu, 0);
        CheckItem(gDevelopMenu, iDevelop, raw);
        if (raw) EnableItem(gDevelopMenu, iCamPreview);
        else     DisableItem(gDevelopMenu, iCamPreview);
    } else {
        DisableItem(gViewMenu, iFit);
        DisableItem(gViewMenu, iZoom14);
        DisableItem(gViewMenu, iZoom12);
        DisableItem(gViewMenu, iZoom11);
        CheckItem(gViewMenu, iFit, false);
        CheckItem(gViewMenu, iZoom14, false);
        CheckItem(gViewMenu, iZoom12, false);
        CheckItem(gViewMenu, iZoom11, false);
        DisableItem(gDevelopMenu, 0);
    }
    {
        short i;
        for (i = 0; i < 3; i++) {
            CheckItem(gDevelopMenu, (short)(iWBFirst + i), NefDoc_GetRawSetting(kRawWB) == i);
            CheckItem(gDevelopMenu, (short)(iContrastFirst + i), NefDoc_GetRawSetting(kRawContrast) == i);
        }
        for (i = 0; i < 5; i++)
            CheckItem(gDevelopMenu, (short)(iBrightFirst + i),
                      NefDoc_GetRawSetting(kRawBrightness) == kBrightValues[i]);
    }
    DrawMenuBar();
}

static void DoAbout(void)
{
    ShowMessage("Ono-Sendai " kAppVersionString kAppEdition,
                "NEF viewer for Mac OS 9 with RAW development by dcraw 9.28 (Dave Coffin). "
                "Copyright \251 2026 Frank Meiners. Free software under the GNU GPL, "
                "version 2 or later, with NO WARRANTY. Source code: retro-workstation.com");
}

static void DoMenuCommand(long choice)
{
    short menu = HiWord(choice), item = LoWord(choice);
    Str255 name;

    switch (menu) {
    case mApple:
        if (item == iAbout) DoAbout();
        else {
            GetMenuItemText(gAppleMenu, item, name);
            OpenDeskAcc(name);
        }
        break;
    case mFile:
        if (item == iOpen) DoOpen();
        else if (item == iBrowse) DoBrowse();
        else if (item == iClose) CloseAnyWindow(FrontDoc());
        else if (item == iSave) NefDoc_SaveJPEG(FrontDoc(), false);
        else if (item == iSaveSmall) NefDoc_SaveJPEG(FrontDoc(), true);
        else if (item == iSaveTiff) NefDoc_SaveTIFF(FrontDoc(), false);
        else if (item == iSaveTiffFull) NefDoc_SaveTIFF(FrontDoc(), true);
        else if (item == iQuit) gDone = true;
        break;
    case mEdit:
        SystemEdit((short)(item - 1));   /* only enabled for desk accessories */
        break;
    case mView:
        if (item == iFit)         NefDoc_SetZoom(FrontDoc(), kZoomFit);
        else if (item == iZoom14) NefDoc_SetZoom(FrontDoc(), kZoom14);
        else if (item == iZoom12) NefDoc_SetZoom(FrontDoc(), kZoom12);
        else if (item == iZoom11) NefDoc_SetZoom(FrontDoc(), kZoom11);
        else if (item == iShowInfo) InfoPal_Toggle();
        else if (item == iShowDevelop) DevPal_Toggle();
        break;
    case mDevelop:
        if (item == iDevelop)
            NefDoc_DevelopRaw(FrontDoc());
        else if (item == iCamPreview)
            NefDoc_ShowCameraPreview(FrontDoc());
        else if (item >= iWBFirst && item < iWBFirst + 3)
            NefDoc_SetRawSetting(FrontDoc(), kRawWB, (short)(item - iWBFirst));
        else if (item >= iBrightFirst && item < iBrightFirst + 5)
            NefDoc_SetRawSetting(FrontDoc(), kRawBrightness, kBrightValues[item - iBrightFirst]);
        else if (item >= iContrastFirst && item < iContrastFirst + 3)
            NefDoc_SetRawSetting(FrontDoc(), kRawContrast, (short)(item - iContrastFirst));
        break;
    }
    HiliteMenu(0);
}

/* ---- events ----------------------------------------------------------- */

static void DoMouseDown(EventRecord *ev)
{
    WindowPtr w;
    short     part = FindWindow(ev->where, &w);
    Rect      dragBounds;

    switch (part) {
    case inMenuBar:
        AdjustMenus();
        DoMenuCommand(MenuSelect(ev->where));
        break;
    case inSysWindow:
        SystemClick(ev, w);
        break;
    case inDrag:
        dragBounds = qd.screenBits.bounds;
        DragWindow(w, ev->where, &dragBounds);
        break;
    case inGoAway:
        if (TrackGoAway(w, ev->where)) CloseAnyWindow(w);
        break;
    case inContent:
        if (InfoPal_IsWindow(w)) break;         /* nothing to click in the palette */
        if (DevPal_IsWindow(w)) { DevPal_Click(w, ev, FrontDoc()); break; }
        if (w != FrontDoc()) SelectWindow(w);
        else if (NefDoc_IsDocWindow(w)) NefDoc_Click(w, ev);
        else if (Browser_IsWindow(w)) Browser_Click(w, ev);
        break;
    case inGrow:
        if (NefDoc_IsDocWindow(w)) NefDoc_Grow(w, ev->where);
        else if (Browser_IsWindow(w)) Browser_Grow(w, ev->where);
        break;
    case inZoomIn:
    case inZoomOut:
        if (NefDoc_IsDocWindow(w)) NefDoc_ZoomBox(w, ev->where, part);
        else if (Browser_IsWindow(w)) Browser_ZoomBox(w, ev->where, part);
        break;
    }
}

static void DoUpdate(WindowPtr w)
{
    GrafPtr old;

    GetPort(&old);
    SetPort(w);
    BeginUpdate(w);
    if (NefDoc_IsDocWindow(w)) NefDoc_Draw(w);
    else if (Browser_IsWindow(w)) Browser_Draw(w);
    else if (InfoPal_IsWindow(w)) InfoPal_Draw(w);
    else if (DevPal_IsWindow(w)) DevPal_Draw(w);
    EndUpdate(w);
    SetPort(old);
}

static void HandleEvent(EventRecord *ev)
{
    char key;

    switch (ev->what) {
    case mouseDown:
        DoMouseDown(ev);
        break;
    case keyDown:
    case autoKey:
        key = (char)(ev->message & charCodeMask);
        if (ev->modifiers & cmdKey) {
            AdjustMenus();
            DoMenuCommand(MenuKey(key));
        } else if (Browser_IsWindow(FrontDoc())) {
            Browser_Key(FrontDoc(), (unsigned char)key);  /* arrows, return */
        } else {
            NefDoc_Key(FrontDoc(), (unsigned char)key);   /* arrows */
        }
        break;
    case activateEvt:
        NefDoc_Activate((WindowPtr)ev->message, (ev->modifiers & activeFlag) != 0);
        Browser_Activate((WindowPtr)ev->message, (ev->modifiers & activeFlag) != 0);
        break;
    case updateEvt:
        DoUpdate((WindowPtr)ev->message);
        break;
    case osEvt:
        if (((ev->message >> 24) & 0xFF) == suspendResumeMessage) {
            /* palettes are hidden while another program is in front */
            if (ev->message & resumeFlag) { if (gHasFloating) ShowFloatingWindows(); InitCursor(); }
            else if (gHasFloating) HideFloatingWindows();
        }
        break;
    case kHighLevelEvent:
        if (gHasAppleEvents) AEProcessAppleEvent(ev);
        break;
    }
}

int main(void)
{
    EventRecord ev;

    InitToolbox();
#ifdef ONO_G4
    /* this file is generic PowerPC code; the G4 parts must not run without
       AltiVec (an illegal instruction would crash the Mac) */
    {
        long resp;
        if (Gestalt(gestaltPowerPCProcessorFeatures, &resp) != noErr ||
            (resp & (1L << gestaltPowerPCHasVectorInstructions)) == 0) {
            ShowMessage("This version of Ono-Sendai needs a PowerPC G4 processor.",
                        "It uses the G4's AltiVec unit. Please use the standard "
                        "version of Ono-Sendai on this Mac.");
            return 0;
        }
    }
#endif
    NefDoc_Init();              /* QuickTime for the picture (M3) */
    Browser_Init();
    SetUpMenus();
    InstallAppleEvents();
    AdjustMenus();

    while (!gDone) {
        /* thumbnails still to load: do not sleep, load one per round */
        if (WaitNextEvent(everyEvent, &ev, Browser_HasWork() ? 0 : 30, NULL))
            HandleEvent(&ev);
        else if (Browser_HasWork())
            Browser_Idle();
        /* keep the menu bar in step with the front window (View, Save, Close) */
        if (FrontDoc() != gMenuFront) {
            gMenuFront = FrontDoc();
            AdjustMenus();
        }
        InfoPal_Sync(FrontDoc());   /* recomputes only after a change */
        DevPal_Sync(FrontDoc());
    }
    Browser_CloseAll();
    NefDoc_CloseAll();
    return 0;
}
