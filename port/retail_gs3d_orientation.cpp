#include "retail_gs3d_orientation.h"

#include "world_host_boundary.h"

// 0x2dc294: `str r0, [s_orientation]`; Application::GetInstance 0x2d528c ->+0x24 vt+0x18 (CIrrDeviceStub::
// getVideoDriver, a field read); 0x2dc2aa: vt+0x19c(driver, s_orientation); 0x2dc2b6: vt+0x1a4(driver,
// s_orientation).
void RetailGS3DOrientation::setCurrentOrientation(std::int32_t orientation) {
    currentOrientation = orientation;
    driver.ortho = currentOrientation;         // CCommonGLDriver::setOrthoOrientation 0x2c460d: +0x4bc
    driver.orientation3D = currentOrientation; // CCommonGLDriver::setOrientation3D 0x2c4625: +0x4c0
}

// 0x2e735e: `ldrb b_isAutoOri; bne -> 2`; 0x2e736a: `ldr s_orientation; cmp 3; beq -> 0`; else 1.
std::int32_t RetailGS3DOrientation::optionOrientation() const {
    if (isAutoOri)
        return 2;
    return currentOrientation == 3 ? 0 : 1;
}

// 0x2e7614: bl SetOrientation(eOrientation) 0x2e75f0: `movs r0, #0; bl SetCurrentOrientation`, then
// `strb #0, [b_isAutoOri]`.
void RetailGS3DOrientation::setOptionOrientation(std::int32_t) {
    setCurrentOrientation(0);
    isAutoOri = false;
}

// 0x2d588c: bl GetOrientation; 0x2d5890: bl SetOrientation(int) with GetOrientation's r0.
void RetailGS3DOrientation::initWin32() { setOptionOrientation(optionOrientation()); }
