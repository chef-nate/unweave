#pragma once
namespace dashboard {
struct Layout {
    int width, height;
    bool narrow = width < 120;
    bool roomy = !narrow && height >= 44;
    bool small = height < 30;
    int side = narrow ? 19 : 29;
    int gap = narrow ? 1 : 2;
    int content = width - side - gap - 8;
    int pad = height >= 44 ? 1 : 0;
    int body = height - 4 - pad - roomy;
    int inspector = roomy ? 12 : content < 86 ? 11 : 10;
    int capacity(bool open) const { return body - (roomy ? 7 : 6) - (open ? inspector + 1 : 0); }
    bool fits() const { return width >= 80 && height >= 24; }
};
} // namespace dashboard
