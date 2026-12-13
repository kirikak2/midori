#ifndef SCREEN_LAYOUT_H
#define SCREEN_LAYOUT_H

#include "ui_manager.h"

#ifdef __cplusplus

struct LayoutDef;
class KeysView;
class XYPadView;

// Shows one script-defined layout (docs/UI_LAYOUT_DSL.md): pads, knobs and
// the XYPad / Tombola / Keys views at the rectangles Ruby resolved from its grid.
// Which of the (up to four) layouts is shown is the screen argument, so every
// layout is the same UI_SCREEN_LAYOUT with a different slot.
//
// Pads and knobs are drawn and operated here, from the shared widget drawing
// (ui_widgets.h). Each keyboard has a KeysView of its own here (any number,
// each a keyboard of its own), and each XYPad an XYPadView. The Tombola is its own screen's view, narrowed
// to the widget's cell while this screen shows: one model each, so at most
// one of each per layout.
class ScreenLayout : public Screen {
public:
    ScreenLayout();
    ~ScreenLayout() override = default;

    void enter() override;
    void leave() override;
    void update() override;
    void draw() override;
    void onTouch(int touchId, int x, int y, bool pressed) override;
    void onTouchMove(int touchId, int x, int y) override;
    void onShowArg(int arg) override;
    const char* getTitle() override;
    const char* getNavCenterLabel() override;

private:
    bool m_isActive;
    int m_slot;
    uint32_t m_version;   // Of the layout the views were attached for
    char m_title[UI_LAYOUT_TITLE_LEN];

    // Which views are borrowed into this screen, so leave() can return them
    bool m_hasTombola;
    // One view per keys widget, by widget id (nullptr for the others), and
    // likewise one per xypad widget. The tables (UI_LAYOUT_MAX_WIDGETS each)
    // are on the heap, made on the first attach: this screen is a static
    // object (docs/MEMORY_ALLOCATION.md). nullptr until then.
    KeysView** m_keyViews;
    KeysView* keyView(int id) const;
    XYPadView** m_xyViews;
    XYPadView* xyView(int id) const;
    bool m_hasTempo;
    bool m_hasSequencer;
    bool m_hasTimer;

    // What each finger is holding: a widget id, or -1. Pads and knobs are
    // handled here; a finger that landed on a view is forwarded to it.
    int m_touchOwner[MAX_TOUCH_POINTS];
    uint8_t m_ownerKind[MAX_TOUCH_POINTS];   // ui_widget_kind_t of the owner
    int m_lastX[MAX_TOUCH_POINTS];
    int m_lastY[MAX_TOUCH_POINTS];
    // Unquantized knob value being turned (see ScreenKnobs::m_accum)
    float m_accum[MAX_TOUCH_POINTS];
    bool m_moved[MAX_TOUCH_POINTS];
    // Envelope handle being dragged (0..3), and where it sat relative to the
    // finger when grabbed, so it does not jump to the fingertip
    int8_t m_envHandle[MAX_TOUCH_POINTS];
    float m_grabDx[MAX_TOUCH_POINTS];
    float m_grabDy[MAX_TOUCH_POINTS];

    void attachViews(LayoutDef* def);
    void detachViews();
    void releaseTouches(LayoutDef* def, bool notify);

    int hitTest(LayoutDef* def, int x, int y);
    bool isHeld(int id, int exceptTouch);
    uint8_t envGrabbed(int id, int exceptTouch);
    void paintWidget(LayoutDef* def, int id);

    void padPress(LayoutDef* def, int id, bool pressed);
};

ScreenLayout& getScreenLayout();

#endif // __cplusplus

#endif // SCREEN_LAYOUT_H
