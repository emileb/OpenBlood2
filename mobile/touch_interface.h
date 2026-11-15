#ifndef touch_interface_h
#define touch_interface_h

#include "touch_interface_base.h"

// OpenBlood2's TouchInterface; Clibs' touch_interface_base.cpp and android_jni_inc.cpp
// include this header (mobile/ is first on the include path).
class TouchInterface : public TouchInterfaceBase
{
public:
    void createControls(std::string filesPath);

    void openGLEnd();

    void openGLStart();

    void blankButton(int state, int code);

    void newFrame();

    void newGLContext();

    void mouseMove(int action, float x, float y, float mouse_x, float mouse_y);
};

#endif /* touch_interface_h */
