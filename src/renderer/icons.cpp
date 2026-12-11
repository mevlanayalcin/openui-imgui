// openui_imgui — icons.cpp
// Procedural Lucide-style icons. Coordinates are normalised to a 1x1 box so a single
// routine covers every size from 12px inline glyphs to 64px card art.
#include "openui_imgui/icons.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace openui::imgui_ui {
namespace {

struct Pen {
  ImDrawList* draw;
  ImVec2 origin;
  float size;
  ImU32 color;
  float thickness;

  ImVec2 at(float x, float y) const {
    return ImVec2(origin.x + (x - 0.5f) * size, origin.y + (y - 0.5f) * size);
  }
  void line(float x0, float y0, float x1, float y1) const {
    draw->AddLine(at(x0, y0), at(x1, y1), color, thickness);
  }
  void poly(const float* xy, int count, bool closed = false) const {
    ImVec2 points[16];
    for (int i = 0; i < count && i < 16; i++) points[i] = at(xy[i * 2], xy[i * 2 + 1]);
    draw->AddPolyline(points, count, color, closed ? ImDrawFlags_Closed : 0, thickness);
  }
  void circle(float x, float y, float r) const {
    draw->AddCircle(at(x, y), r * size, color, 0, thickness);
  }
  void dot(float x, float y, float r) const {
    draw->AddCircleFilled(at(x, y), r * size, color);
  }
  void rect(float x0, float y0, float x1, float y1, float rounding = 0.0f) const {
    draw->AddRect(at(x0, y0), at(x1, y1), color, rounding * size, 0, thickness);
  }
  void rectFilled(float x0, float y0, float x1, float y1, float rounding = 0.0f) const {
    draw->AddRectFilled(at(x0, y0), at(x1, y1), color, rounding * size);
  }
  void arc(float x, float y, float r, float a0, float a1) const {
    draw->PathArcTo(at(x, y), r * size, a0, a1, 24);
    draw->PathStroke(color, 0, thickness);
  }
  void triangle(float x0, float y0, float x1, float y1, float x2, float y2) const {
    draw->PathLineTo(at(x0, y0));
    draw->PathLineTo(at(x1, y1));
    draw->PathLineTo(at(x2, y2));
    draw->PathFillConvex(color);
  }
  void bezier(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3) const {
    draw->AddBezierCubic(at(x0, y0), at(x1, y1), at(x2, y2), at(x3, y3), color, thickness);
  }
  void bezier(float x0, float y0, float x1, float y1, float x2, float y2) const {
    draw->AddBezierQuadratic(at(x0, y0), at(x1, y1), at(x2, y2), color, thickness);
  }
};

constexpr float kDeg = 3.14159265358979323846f / 180.0f;

void checkIcon(const Pen& p) {
  const float pts[] = {0.24f, 0.53f, 0.42f, 0.71f, 0.77f, 0.31f};
  p.poly(pts, 3);
}

void circleCheckIcon(const Pen& p) {
  p.circle(0.5f, 0.5f, 0.40f);
  const float pts[] = {0.31f, 0.52f, 0.44f, 0.65f, 0.69f, 0.37f};
  p.poly(pts, 3);
}

void circleXIcon(const Pen& p) {
  p.circle(0.5f, 0.5f, 0.40f);
  p.line(0.36f, 0.36f, 0.64f, 0.64f);
  p.line(0.64f, 0.36f, 0.36f, 0.64f);
}

void xIcon(const Pen& p) {
  p.line(0.26f, 0.26f, 0.74f, 0.74f);
  p.line(0.74f, 0.26f, 0.26f, 0.74f);
}

void alertTriangleIcon(const Pen& p) {
  const float pts[] = {0.5f, 0.13f, 0.93f, 0.85f, 0.07f, 0.85f};
  p.poly(pts, 3, true);
  p.line(0.5f, 0.38f, 0.5f, 0.58f);
  p.dot(0.5f, 0.71f, 0.045f);
}

void alertCircleIcon(const Pen& p) {
  p.circle(0.5f, 0.5f, 0.40f);
  p.line(0.5f, 0.30f, 0.5f, 0.55f);
  p.dot(0.5f, 0.70f, 0.045f);
}

void infoIcon(const Pen& p) {
  p.circle(0.5f, 0.5f, 0.40f);
  p.line(0.5f, 0.46f, 0.5f, 0.70f);
  p.dot(0.5f, 0.32f, 0.045f);
}

void plusIcon(const Pen& p) {
  p.line(0.5f, 0.20f, 0.5f, 0.80f);
  p.line(0.20f, 0.5f, 0.80f, 0.5f);
}

void minusIcon(const Pen& p) {
  p.line(0.20f, 0.5f, 0.80f, 0.5f);
}

void chevronDownIcon(const Pen& p) {
  const float pts[] = {0.28f, 0.40f, 0.5f, 0.62f, 0.72f, 0.40f};
  p.poly(pts, 3);
}

void chevronUpIcon(const Pen& p) {
  const float pts[] = {0.28f, 0.60f, 0.5f, 0.38f, 0.72f, 0.60f};
  p.poly(pts, 3);
}

void chevronLeftIcon(const Pen& p) {
  const float pts[] = {0.60f, 0.26f, 0.38f, 0.5f, 0.60f, 0.74f};
  p.poly(pts, 3);
}

void chevronRightIcon(const Pen& p) {
  const float pts[] = {0.40f, 0.26f, 0.62f, 0.5f, 0.40f, 0.74f};
  p.poly(pts, 3);
}

void chevronsRightIcon(const Pen& p) {
  const float a[] = {0.34f, 0.26f, 0.54f, 0.5f, 0.34f, 0.74f};
  const float b[] = {0.52f, 0.26f, 0.72f, 0.5f, 0.52f, 0.74f};
  p.poly(a, 3);
  p.poly(b, 3);
}

void arrowRightIcon(const Pen& p) {
  p.line(0.18f, 0.5f, 0.80f, 0.5f);
  const float head[] = {0.60f, 0.30f, 0.82f, 0.5f, 0.60f, 0.70f};
  p.poly(head, 3);
}

void arrowUpIcon(const Pen& p) {
  p.line(0.5f, 0.80f, 0.5f, 0.18f);
  const float head[] = {0.30f, 0.38f, 0.5f, 0.18f, 0.70f, 0.38f};
  p.poly(head, 3);
}

void arrowDownIcon(const Pen& p) {
  p.line(0.5f, 0.18f, 0.5f, 0.80f);
  const float head[] = {0.30f, 0.62f, 0.5f, 0.82f, 0.70f, 0.62f};
  p.poly(head, 3);
}

void externalLinkIcon(const Pen& p) {
  const float pts[] = {0.56f, 0.20f, 0.80f, 0.20f, 0.80f, 0.44f};
  p.poly(pts, 3);
  p.line(0.80f, 0.20f, 0.50f, 0.50f);
  const float box[] = {0.70f, 0.56f, 0.70f, 0.80f, 0.20f, 0.80f, 0.20f, 0.30f, 0.44f, 0.30f};
  p.poly(box, 5);
}

void copyIcon(const Pen& p) {
  p.rect(0.36f, 0.36f, 0.82f, 0.82f, 0.08f);
  const float back[] = {0.64f, 0.36f, 0.64f, 0.18f, 0.18f, 0.18f, 0.18f, 0.64f, 0.36f, 0.64f};
  p.poly(back, 5);
}

void calendarIcon(const Pen& p) {
  p.rect(0.16f, 0.24f, 0.84f, 0.84f, 0.08f);
  p.line(0.16f, 0.40f, 0.84f, 0.40f);
  p.line(0.34f, 0.14f, 0.34f, 0.28f);
  p.line(0.66f, 0.14f, 0.66f, 0.28f);
}

void clockIcon(const Pen& p) {
  p.circle(0.5f, 0.5f, 0.40f);
  p.line(0.5f, 0.5f, 0.5f, 0.28f);
  p.line(0.5f, 0.5f, 0.66f, 0.58f);
}

void searchIcon(const Pen& p) {
  p.circle(0.44f, 0.44f, 0.27f);
  p.line(0.65f, 0.65f, 0.84f, 0.84f);
}

void barChartIcon(const Pen& p) {
  p.line(0.20f, 0.20f, 0.20f, 0.82f);
  p.line(0.38f, 0.82f, 0.38f, 0.44f);
  p.line(0.56f, 0.82f, 0.56f, 0.28f);
  p.line(0.74f, 0.82f, 0.74f, 0.56f);
}

void barChartHorizontalIcon(const Pen& p) {
  p.line(0.18f, 0.20f, 0.82f, 0.20f);
  p.line(0.18f, 0.40f, 0.62f, 0.40f);
  p.line(0.18f, 0.60f, 0.78f, 0.60f);
  p.line(0.18f, 0.80f, 0.50f, 0.80f);
}

void lineChartIcon(const Pen& p) {
  const float pts[] = {0.18f, 0.70f, 0.38f, 0.46f, 0.54f, 0.60f, 0.82f, 0.26f};
  p.poly(pts, 4);
}

void trendingUpIcon(const Pen& p) {
  const float pts[] = {0.18f, 0.70f, 0.42f, 0.46f, 0.58f, 0.60f, 0.82f, 0.32f};
  p.poly(pts, 4);
  const float head[] = {0.62f, 0.30f, 0.82f, 0.30f, 0.82f, 0.50f};
  p.poly(head, 3);
}

void trendingDownIcon(const Pen& p) {
  const float pts[] = {0.18f, 0.32f, 0.42f, 0.56f, 0.58f, 0.42f, 0.82f, 0.68f};
  p.poly(pts, 4);
  const float head[] = {0.62f, 0.70f, 0.82f, 0.70f, 0.82f, 0.50f};
  p.poly(head, 3);
}

void pieChartIcon(const Pen& p) {
  p.circle(0.5f, 0.5f, 0.38f);
  p.line(0.5f, 0.5f, 0.5f, 0.12f);
  p.line(0.5f, 0.5f, 0.86f, 0.62f);
}

void activityIcon(const Pen& p) {
  const float pts[] = {0.12f, 0.52f, 0.32f, 0.52f, 0.42f, 0.24f, 0.58f, 0.76f, 0.68f, 0.52f,
                       0.88f, 0.52f};
  p.poly(pts, 6);
}

void serverIcon(const Pen& p) {
  p.rect(0.16f, 0.16f, 0.84f, 0.44f, 0.06f);
  p.rect(0.16f, 0.56f, 0.84f, 0.84f, 0.06f);
  p.dot(0.30f, 0.30f, 0.04f);
  p.dot(0.30f, 0.70f, 0.04f);
}

void databaseIcon(const Pen& p) {
  p.bezier(0.18f, 0.26f, 0.18f, 0.14f, 0.82f, 0.14f, 0.82f, 0.26f);
  p.bezier(0.82f, 0.26f, 0.82f, 0.38f, 0.18f, 0.38f, 0.18f, 0.26f);
  p.line(0.18f, 0.26f, 0.18f, 0.74f);
  p.line(0.82f, 0.26f, 0.82f, 0.74f);
  p.bezier(0.18f, 0.74f, 0.18f, 0.86f, 0.82f, 0.86f, 0.82f, 0.74f);
  p.bezier(0.18f, 0.50f, 0.18f, 0.62f, 0.82f, 0.62f, 0.82f, 0.50f);
}

void shieldIcon(const Pen& p) {
  const float pts[] = {0.5f, 0.12f, 0.84f, 0.26f, 0.84f, 0.52f, 0.5f, 0.88f,
                       0.16f, 0.52f, 0.16f, 0.26f};
  p.poly(pts, 6, true);
}

void zapIcon(const Pen& p) {
  const float pts[] = {0.56f, 0.10f, 0.28f, 0.54f, 0.48f, 0.54f, 0.42f, 0.90f,
                       0.72f, 0.44f, 0.52f, 0.44f};
  p.poly(pts, 6, true);
}

void flameIcon(const Pen& p) {
  p.bezier(0.5f, 0.12f, 0.40f, 0.34f, 0.22f, 0.44f, 0.22f, 0.62f);
  p.bezier(0.22f, 0.80f, 0.34f, 0.90f, 0.5f, 0.90f);
  p.bezier(0.5f, 0.90f, 0.66f, 0.90f, 0.78f, 0.80f, 0.78f, 0.62f);
  p.bezier(0.78f, 0.44f, 0.62f, 0.34f, 0.5f, 0.12f, 0.5f, 0.12f);
}

void planeIcon(const Pen& p) {
  const float pts[] = {0.5f, 0.10f, 0.86f, 0.84f, 0.5f, 0.66f, 0.14f, 0.84f};
  p.poly(pts, 4, true);
}

void trainIcon(const Pen& p) {
  p.rect(0.22f, 0.12f, 0.78f, 0.70f, 0.14f);
  p.line(0.22f, 0.42f, 0.78f, 0.42f);
  p.dot(0.35f, 0.26f, 0.04f);
  p.dot(0.65f, 0.26f, 0.04f);
  p.line(0.30f, 0.70f, 0.20f, 0.88f);
  p.line(0.70f, 0.70f, 0.80f, 0.88f);
}

void carIcon(const Pen& p) {
  p.bezier(0.14f, 0.64f, 0.22f, 0.42f, 0.34f, 0.32f, 0.5f, 0.32f);
  p.bezier(0.5f, 0.32f, 0.66f, 0.32f, 0.78f, 0.42f, 0.86f, 0.64f);
  p.line(0.14f, 0.64f, 0.86f, 0.64f);
  p.line(0.14f, 0.64f, 0.14f, 0.76f);
  p.line(0.86f, 0.64f, 0.86f, 0.76f);
  p.dot(0.30f, 0.76f, 0.07f);
  p.dot(0.70f, 0.76f, 0.07f);
}

void mapPinIcon(const Pen& p) {
  p.bezier(0.5f, 0.88f, 0.22f, 0.66f, 0.16f, 0.44f, 0.26f, 0.28f);
  p.bezier(0.26f, 0.28f, 0.34f, 0.14f, 0.66f, 0.14f, 0.74f, 0.28f);
  p.bezier(0.74f, 0.28f, 0.84f, 0.44f, 0.78f, 0.66f, 0.5f, 0.88f);
  p.circle(0.5f, 0.44f, 0.13f);
}

void userIcon(const Pen& p) {
  p.circle(0.5f, 0.34f, 0.18f);
  p.bezier(0.18f, 0.86f, 0.20f, 0.62f, 0.34f, 0.58f, 0.5f, 0.58f);
  p.bezier(0.5f, 0.58f, 0.66f, 0.58f, 0.80f, 0.62f, 0.82f, 0.86f);
}

void usersIcon(const Pen& p) {
  p.circle(0.36f, 0.34f, 0.15f);
  p.bezier(0.10f, 0.84f, 0.12f, 0.64f, 0.24f, 0.58f, 0.36f, 0.58f);
  p.bezier(0.36f, 0.58f, 0.48f, 0.58f, 0.58f, 0.64f, 0.62f, 0.78f);
  p.circle(0.70f, 0.36f, 0.13f);
  p.bezier(0.62f, 0.60f, 0.74f, 0.56f, 0.90f, 0.62f, 0.90f, 0.84f);
}

void settingsIcon(const Pen& p) {
  p.circle(0.5f, 0.5f, 0.16f);
  p.circle(0.5f, 0.5f, 0.34f);
  for (int i = 0; i < 8; i++) {
    const float a = static_cast<float>(i) * 45.0f * kDeg;
    p.line(0.5f + std::cos(a) * 0.34f, 0.5f + std::sin(a) * 0.34f, 0.5f + std::cos(a) * 0.46f,
           0.5f + std::sin(a) * 0.46f);
  }
}

void fileCodeIcon(const Pen& p) {
  const float pts[] = {0.56f, 0.12f, 0.24f, 0.12f, 0.24f, 0.88f, 0.76f, 0.88f, 0.76f, 0.34f};
  p.poly(pts, 5);
  p.line(0.56f, 0.12f, 0.56f, 0.34f);
  p.line(0.56f, 0.34f, 0.76f, 0.34f);
  const float left[] = {0.44f, 0.52f, 0.34f, 0.62f, 0.44f, 0.72f};
  const float right[] = {0.56f, 0.52f, 0.66f, 0.62f, 0.56f, 0.72f};
  p.poly(left, 3);
  p.poly(right, 3);
}

void fileTextIcon(const Pen& p) {
  const float pts[] = {0.56f, 0.12f, 0.24f, 0.12f, 0.24f, 0.88f, 0.76f, 0.88f, 0.76f, 0.34f};
  p.poly(pts, 5);
  p.line(0.56f, 0.12f, 0.56f, 0.34f);
  p.line(0.56f, 0.34f, 0.76f, 0.34f);
  p.line(0.34f, 0.52f, 0.66f, 0.52f);
  p.line(0.34f, 0.66f, 0.66f, 0.66f);
}

void starIcon(const Pen& p) {
  ImVec2 points[10];
  for (int i = 0; i < 10; i++) {
    const float angle = (-90.0f + static_cast<float>(i) * 36.0f) * kDeg;
    const float r = (i % 2 == 0) ? 0.42f : 0.18f;
    points[i] = p.at(0.5f + std::cos(angle) * r, 0.5f + std::sin(angle) * r);
  }
  p.draw->AddPolyline(points, 10, p.color, ImDrawFlags_Closed, p.thickness);
}

void heartIcon(const Pen& p) {
  p.bezier(0.5f, 0.84f, 0.16f, 0.60f, 0.12f, 0.44f, 0.24f, 0.30f);
  p.bezier(0.24f, 0.30f, 0.38f, 0.14f, 0.58f, 0.20f, 0.60f, 0.40f);
  p.bezier(0.60f, 0.40f, 0.64f, 0.24f, 0.84f, 0.20f, 0.88f, 0.38f);
  p.bezier(0.88f, 0.38f, 0.90f, 0.58f, 0.68f, 0.72f, 0.5f, 0.84f);
}

void playIcon(const Pen& p) {
  const float pts[] = {0.30f, 0.16f, 0.84f, 0.5f, 0.30f, 0.84f};
  p.poly(pts, 3, true);
}

void pauseIcon(const Pen& p) {
  p.line(0.36f, 0.20f, 0.36f, 0.80f);
  p.line(0.64f, 0.20f, 0.64f, 0.80f);
}

// Circular "refresh" arrow: a 280-degree ring around the centre with a filled arrowhead on
// the clockwise tangent at its end. Every vertex stays inside 0.44 of the 1x1 box, so the
// glyph keeps its shape even when drawn at 13-15px inside an icon button.
void refreshIcon(const Pen& p) {
  constexpr float kRadius = 0.33f;
  const float start = -20.0f * kDeg; // upper right
  const float sweep = 280.0f * kDeg;
  p.arc(0.5f, 0.5f, kRadius, start, start + sweep);
  const float tip = start + sweep;
  const float nx = std::cos(tip);
  const float ny = std::sin(tip);
  const float tx = -ny; // tangent along the sweep direction
  const float ty = nx;
  const float px = 0.5f + kRadius * nx;
  const float py = 0.5f + kRadius * ny;
  p.triangle(px + tx * 0.14f, py + ty * 0.14f,
             px - tx * 0.09f + nx * 0.11f, py - ty * 0.09f + ny * 0.11f,
             px - tx * 0.09f - nx * 0.11f, py - ty * 0.09f - ny * 0.11f);
}

void downloadIcon(const Pen& p) {
  p.line(0.5f, 0.14f, 0.5f, 0.62f);
  const float head[] = {0.32f, 0.46f, 0.5f, 0.64f, 0.68f, 0.46f};
  p.poly(head, 3);
  const float tray[] = {0.18f, 0.70f, 0.18f, 0.86f, 0.82f, 0.86f, 0.82f, 0.70f};
  p.poly(tray, 4);
}

void uploadIcon(const Pen& p) {
  p.line(0.5f, 0.66f, 0.5f, 0.16f);
  const float head[] = {0.32f, 0.34f, 0.5f, 0.14f, 0.68f, 0.34f};
  p.poly(head, 3);
  const float tray[] = {0.18f, 0.70f, 0.18f, 0.86f, 0.82f, 0.86f, 0.82f, 0.70f};
  p.poly(tray, 4);
}

void mailIcon(const Pen& p) {
  p.rect(0.14f, 0.24f, 0.86f, 0.76f, 0.08f);
  const float flap[] = {0.14f, 0.28f, 0.5f, 0.56f, 0.86f, 0.28f};
  p.poly(flap, 3);
}

void phoneIcon(const Pen& p) {
  p.bezier(0.22f, 0.18f, 0.14f, 0.30f, 0.22f, 0.52f, 0.48f, 0.72f);
  p.bezier(0.48f, 0.72f, 0.70f, 0.88f, 0.82f, 0.82f, 0.84f, 0.72f);
  p.line(0.62f, 0.56f, 0.84f, 0.74f);
}

void trashIcon(const Pen& p) {
  p.line(0.16f, 0.26f, 0.84f, 0.26f);
  p.line(0.38f, 0.16f, 0.62f, 0.16f);
  const float body[] = {0.24f, 0.26f, 0.28f, 0.86f, 0.72f, 0.86f, 0.76f, 0.26f};
  p.poly(body, 4);
  p.line(0.42f, 0.42f, 0.42f, 0.70f);
  p.line(0.58f, 0.42f, 0.58f, 0.70f);
}

void editIcon(const Pen& p) {
  const float body[] = {0.24f, 0.76f, 0.30f, 0.56f, 0.66f, 0.20f, 0.80f, 0.34f, 0.44f, 0.70f};
  p.poly(body, 5, true);
  p.line(0.60f, 0.26f, 0.74f, 0.40f);
}

void filterIcon(const Pen& p) {
  const float pts[] = {0.14f, 0.20f, 0.86f, 0.20f, 0.58f, 0.52f, 0.58f, 0.84f, 0.42f, 0.74f,
                       0.42f, 0.52f};
  p.poly(pts, 6, true);
}

void globeIcon(const Pen& p) {
  p.circle(0.5f, 0.5f, 0.38f);
  p.bezier(0.32f, 0.16f, 0.18f, 0.38f, 0.18f, 0.62f, 0.32f, 0.84f);
  p.bezier(0.68f, 0.16f, 0.82f, 0.38f, 0.82f, 0.62f, 0.68f, 0.84f);
  p.line(0.14f, 0.5f, 0.86f, 0.5f);
}

void lockIcon(const Pen& p) {
  p.rect(0.22f, 0.46f, 0.78f, 0.86f, 0.08f);
  p.bezier(0.34f, 0.46f, 0.34f, 0.22f, 0.66f, 0.22f, 0.66f, 0.46f);
}

void creditCardIcon(const Pen& p) {
  p.rect(0.12f, 0.26f, 0.88f, 0.74f, 0.08f);
  p.line(0.12f, 0.42f, 0.88f, 0.42f);
  p.line(0.26f, 0.58f, 0.40f, 0.58f);
}

void dollarSignIcon(const Pen& p) {
  p.line(0.5f, 0.12f, 0.5f, 0.88f);
  p.bezier(0.70f, 0.30f, 0.56f, 0.20f, 0.30f, 0.22f, 0.30f, 0.42f);
  p.bezier(0.30f, 0.42f, 0.30f, 0.58f, 0.70f, 0.56f, 0.70f, 0.74f);
  p.bezier(0.70f, 0.74f, 0.66f, 0.88f, 0.36f, 0.90f, 0.30f, 0.78f);
}

void receiptIcon(const Pen& p) {
  const float pts[] = {0.24f, 0.14f, 0.76f, 0.14f, 0.76f, 0.86f, 0.62f, 0.78f, 0.5f, 0.86f,
                       0.38f, 0.78f, 0.24f, 0.86f};
  p.poly(pts, 7, true);
  p.line(0.36f, 0.38f, 0.64f, 0.38f);
  p.line(0.36f, 0.54f, 0.64f, 0.54f);
}

void packageIcon(const Pen& p) {
  const float pts[] = {0.5f, 0.12f, 0.86f, 0.30f, 0.86f, 0.70f, 0.5f, 0.88f, 0.14f, 0.70f,
                       0.14f, 0.30f};
  p.poly(pts, 6, true);
  p.line(0.14f, 0.30f, 0.5f, 0.50f);
  p.line(0.86f, 0.30f, 0.5f, 0.50f);
  p.line(0.5f, 0.50f, 0.5f, 0.88f);
}

void truckIcon(const Pen& p) {
  p.rect(0.10f, 0.30f, 0.56f, 0.68f, 0.05f);
  const float cab[] = {0.56f, 0.42f, 0.76f, 0.42f, 0.90f, 0.56f, 0.90f, 0.68f, 0.56f, 0.68f};
  p.poly(cab, 5);
  p.dot(0.30f, 0.74f, 0.07f);
  p.dot(0.74f, 0.74f, 0.07f);
}

void buildingIcon(const Pen& p) {
  p.rect(0.26f, 0.12f, 0.74f, 0.88f, 0.05f);
  p.line(0.38f, 0.28f, 0.38f, 0.28f);
  p.dot(0.38f, 0.30f, 0.035f);
  p.dot(0.62f, 0.30f, 0.035f);
  p.dot(0.38f, 0.48f, 0.035f);
  p.dot(0.62f, 0.48f, 0.035f);
  p.rect(0.44f, 0.66f, 0.56f, 0.88f, 0.02f);
}

void homeIcon(const Pen& p) {
  const float roof[] = {0.12f, 0.50f, 0.5f, 0.16f, 0.88f, 0.50f};
  p.poly(roof, 3);
  const float body[] = {0.22f, 0.46f, 0.22f, 0.86f, 0.78f, 0.86f, 0.78f, 0.46f};
  p.poly(body, 4);
  p.rect(0.42f, 0.62f, 0.58f, 0.86f, 0.02f);
}

void sunIcon(const Pen& p) {
  p.circle(0.5f, 0.5f, 0.18f);
  for (int i = 0; i < 8; i++) {
    const float a = static_cast<float>(i) * 45.0f * kDeg;
    p.line(0.5f + std::cos(a) * 0.30f, 0.5f + std::sin(a) * 0.30f, 0.5f + std::cos(a) * 0.42f,
           0.5f + std::sin(a) * 0.42f);
  }
}

void moonIcon(const Pen& p) {
  p.bezier(0.62f, 0.16f, 0.32f, 0.20f, 0.18f, 0.46f, 0.28f, 0.68f);
  p.bezier(0.28f, 0.68f, 0.38f, 0.86f, 0.62f, 0.90f, 0.76f, 0.80f);
  p.bezier(0.76f, 0.80f, 0.54f, 0.76f, 0.44f, 0.52f, 0.62f, 0.16f);
}

void sparklesIcon(const Pen& p) {
  const float big[] = {0.46f, 0.16f, 0.54f, 0.38f, 0.76f, 0.46f, 0.54f, 0.54f, 0.46f, 0.76f,
                       0.38f, 0.54f, 0.16f, 0.46f, 0.38f, 0.38f};
  p.poly(big, 8, true);
  const float small[] = {0.76f, 0.60f, 0.80f, 0.72f, 0.92f, 0.76f, 0.80f, 0.80f, 0.76f, 0.92f,
                         0.72f, 0.80f, 0.60f, 0.76f, 0.72f, 0.72f};
  p.poly(small, 8, true);
}

void loaderIcon(const Pen& p) {
  for (int i = 0; i < 8; i++) {
    const float a0 = static_cast<float>(i) * 45.0f * kDeg;
    const float a1 = a0 + 28.0f * kDeg;
    p.arc(0.5f, 0.5f, 0.34f, a0, a1);
  }
}

void menuIcon(const Pen& p) {
  p.line(0.18f, 0.30f, 0.82f, 0.30f);
  p.line(0.18f, 0.50f, 0.82f, 0.50f);
  p.line(0.18f, 0.70f, 0.82f, 0.70f);
}

void moreHorizontalIcon(const Pen& p) {
  p.dot(0.26f, 0.5f, 0.055f);
  p.dot(0.50f, 0.5f, 0.055f);
  p.dot(0.74f, 0.5f, 0.055f);
}

void eyeIcon(const Pen& p) {
  p.bezier(0.10f, 0.50f, 0.30f, 0.24f, 0.70f, 0.24f, 0.90f, 0.50f);
  p.bezier(0.90f, 0.50f, 0.70f, 0.76f, 0.30f, 0.76f, 0.10f, 0.50f);
  p.circle(0.5f, 0.50f, 0.14f);
}

void giftIcon(const Pen& p) {
  p.rect(0.16f, 0.40f, 0.84f, 0.86f, 0.05f);
  p.line(0.12f, 0.28f, 0.88f, 0.28f);
  p.line(0.12f, 0.40f, 0.88f, 0.40f);
  p.line(0.50f, 0.28f, 0.50f, 0.86f);
  p.bezier(0.50f, 0.28f, 0.46f, 0.12f, 0.32f, 0.14f, 0.34f, 0.26f);
  p.bezier(0.50f, 0.28f, 0.54f, 0.12f, 0.68f, 0.14f, 0.66f, 0.26f);
}

void bellIcon(const Pen& p) {
  p.bezier(0.24f, 0.68f, 0.28f, 0.52f, 0.24f, 0.24f, 0.50f, 0.20f);
  p.bezier(0.50f, 0.20f, 0.76f, 0.24f, 0.72f, 0.52f, 0.76f, 0.68f);
  p.line(0.18f, 0.68f, 0.82f, 0.68f);
  p.bezier(0.42f, 0.78f, 0.44f, 0.88f, 0.56f, 0.88f);
  p.bezier(0.56f, 0.88f, 0.60f, 0.88f, 0.60f, 0.78f);
}

void sendIcon(const Pen& p) {
  const float pts[] = {0.12f, 0.24f, 0.88f, 0.48f, 0.12f, 0.78f, 0.26f, 0.48f};
  p.poly(pts, 4, true);
}

void circleIcon(const Pen& p) { p.circle(0.5f, 0.5f, 0.34f); }

void squareIcon(const Pen& p) { p.rect(0.24f, 0.24f, 0.76f, 0.76f, 0.10f); }

struct IconDef {
  const char* name;
  void (*draw)(const Pen&);
};

const IconDef kIcons[] = {
    {"activity", activityIcon},
    {"alert-circle", alertCircleIcon},
    {"alert-triangle", alertTriangleIcon},
    {"arrow-down", arrowDownIcon},
    {"arrow-right", arrowRightIcon},
    {"arrow-up", arrowUpIcon},
    {"bar-chart", barChartIcon},
    {"bar-chart-horizontal", barChartHorizontalIcon},
    {"bell", bellIcon},
    {"building", buildingIcon},
    {"calendar", calendarIcon},
    {"car", carIcon},
    {"check", checkIcon},
    {"chevron-down", chevronDownIcon},
    {"chevron-left", chevronLeftIcon},
    {"chevron-right", chevronRightIcon},
    {"chevron-up", chevronUpIcon},
    {"chevrons-right", chevronsRightIcon},
    {"circle", circleIcon},
    {"circle-check", circleCheckIcon},
    {"circle-x", circleXIcon},
    {"clock", clockIcon},
    {"copy", copyIcon},
    {"credit-card", creditCardIcon},
    {"database", databaseIcon},
    {"dollar-sign", dollarSignIcon},
    {"download", downloadIcon},
    {"edit", editIcon},
    {"external-link", externalLinkIcon},
    {"eye", eyeIcon},
    {"file-code", fileCodeIcon},
    {"file-text", fileTextIcon},
    {"filter", filterIcon},
    {"flame", flameIcon},
    {"gift", giftIcon},
    {"globe", globeIcon},
    {"heart", heartIcon},
    {"home", homeIcon},
    {"info", infoIcon},
    {"line-chart", lineChartIcon},
    {"loader", loaderIcon},
    {"lock", lockIcon},
    {"mail", mailIcon},
    {"map-pin", mapPinIcon},
    {"menu", menuIcon},
    {"minus", minusIcon},
    {"moon", moonIcon},
    {"more-horizontal", moreHorizontalIcon},
    {"package", packageIcon},
    {"pause", pauseIcon},
    {"phone", phoneIcon},
    {"pie-chart", pieChartIcon},
    {"plane", planeIcon},
    {"play", playIcon},
    {"plus", plusIcon},
    {"receipt", receiptIcon},
    {"refresh", refreshIcon},
    {"search", searchIcon},
    {"send", sendIcon},
    {"server", serverIcon},
    {"settings", settingsIcon},
    {"shield", shieldIcon},
    {"sparkles", sparklesIcon},
    {"square", squareIcon},
    {"star", starIcon},
    {"sun", sunIcon},
    {"train", trainIcon},
    {"trash", trashIcon},
    {"trending-down", trendingDownIcon},
    {"trending-up", trendingUpIcon},
    {"truck", truckIcon},
    {"upload", uploadIcon},
    {"user", userIcon},
    {"users", usersIcon},
    {"x", xIcon},
    {"zap", zapIcon},
};

constexpr int kIconCount = static_cast<int>(sizeof(kIcons) / sizeof(kIcons[0]));

std::string normalize(std::string name) {
  std::string out;
  out.reserve(name.size());
  for (char c : name) {
    if (c == '_' || c == ' ') {
      out.push_back('-');
    } else if (c >= 'A' && c <= 'Z') {
      out.push_back(static_cast<char>(c - 'A' + 'a'));
    } else {
      out.push_back(c);
    }
  }
  if (out.rfind("lucide-", 0) == 0) out.erase(0, 7);
  if (out.rfind("icon-", 0) == 0) out.erase(0, 5);
  // Collapse a trailing "-icon" so "plane-icon" resolves.
  if (out.size() > 5 && out.compare(out.size() - 5, 5, "-icon") == 0)
    out.erase(out.size() - 5);
  return out;
}

const IconDef* findIcon(const std::string& normalized) {
  for (int i = 0; i < kIconCount; i++)
    if (normalized == kIcons[i].name) return &kIcons[i];
  return nullptr;
}

// Aliases map the wider Lucide vocabulary onto the drawn set.
struct Alias {
  const char* alias;
  const char* target;
};

const Alias kAliases[] = {
    {"circle-dollar-sign", "dollar-sign"},
    {"circle-user", "user"},
    {"user-round", "user"},
    {"settings-2", "settings"},
    {"sliders-horizontal", "settings"},
    {"chart-bar", "bar-chart"},
    {"chart-line", "line-chart"},
    {"chart-pie", "pie-chart"},
    {"chart-column", "bar-chart"},
    {"trending-up-right", "trending-up"},
    {"arrow-trending-up", "trending-up"},
    {"arrow-trending-down", "trending-down"},
    {"circle-help", "info"},
    {"help-circle", "info"},
    {"badge-check", "circle-check"},
    {"check-circle", "circle-check"},
    {"check-circle-2", "circle-check"},
    {"circle-alert", "alert-circle"},
    {"triangle-alert", "alert-triangle"},
    {"octagon-alert", "alert-triangle"},
    {"x-circle", "circle-x"},
    {"edit-2", "edit"},
    {"edit-3", "edit"},
    {"pencil", "edit"},
    {"trash-2", "trash"},
    {"refresh-cw", "refresh"},
    {"refresh-ccw", "refresh"},
    {"rotate-cw", "refresh"},
    {"external-link-2", "external-link"},
    {"link", "external-link"},
    {"calendar-days", "calendar"},
    {"calendar-check", "calendar"},
    {"clock-3", "clock"},
    {"timer", "clock"},
    {"folder", "file-text"},
    {"file", "file-text"},
    {"file-json", "file-code"},
    {"code", "file-code"},
    {"code-xml", "file-code"},
    {"terminal", "file-code"},
    {"laptop", "server"},
    {"cpu", "server"},
    {"hard-drive", "database"},
    {"cloud", "database"},
    {"arrow-up-right", "external-link"},
    {"move-up-right", "external-link"},
    {"wallet", "credit-card"},
    {"banknote", "credit-card"},
    {"coins", "dollar-sign"},
    {"piggy-bank", "dollar-sign"},
    {"percent", "dollar-sign"},
    {"shopping-cart", "package"},
    {"shopping-bag", "package"},
    {"box", "package"},
    {"briefcase", "building"},
    {"landmark", "building"},
    {"factory", "building"},
    {"hotel", "building"},
    {"bed", "home"},
    {"utensils", "flame"},
    {"coffee", "flame"},
    {"leaf", "flame"},
    {"droplet", "flame"},
    {"wind", "activity"},
    {"wifi", "activity"},
    {"signal", "activity"},
    {"battery", "activity"},
    {"gauge", "activity"},
    {"target", "circle"},
    {"crosshair", "map-pin"},
    {"navigation", "map-pin"},
    {"compass", "globe"},
    {"earth", "globe"},
    {"map", "map-pin"},
    {"anchor", "map-pin"},
    {"rocket", "plane"},
    {"ship", "plane"},
    {"bike", "car"},
    {"bus", "train"},
    {"luggage", "package"},
    {"ticket", "receipt"},
    {"tag", "receipt"},
    {"bookmark", "star"},
    {"award", "star"},
    {"trophy", "star"},
    {"medal", "star"},
    {"thumb-up", "check"},
    {"thumbs-up", "check"},
    {"smile", "heart"},
    {"sun-medium", "sun"},
    {"cloud-sun", "sun"},
    {"sparkle", "sparkles"},
    {"wand-sparkles", "sparkles"},
    {"stars", "sparkles"},
    {"message-square", "send"},
    {"send-horizontal", "send"},
    {"chat", "send"},
    {"inbox", "mail"},
    {"at-sign", "mail"},
    {"lock-keyhole", "lock"},
    {"key", "lock"},
    {"fingerprint", "shield"},
    {"shield-check", "shield"},
    {"shield-alert", "shield"},
    {"key-round", "lock"},
    {"plus-circle", "plus"},
    {"minus-circle", "minus"},
    {"more-vertical", "more-horizontal"},
    {"ellipsis", "more-horizontal"},
    {"grip", "menu"},
    {"list", "menu"},
    {"layout-grid", "square"},
    {"grid", "square"},
    {"panel-left", "square"},
    {"sidebar", "square"},
    {"layers", "square"},
    {"table", "bar-chart-horizontal"},
    {"columns", "bar-chart-horizontal"},
    {"rows", "bar-chart-horizontal"},
    {"filter-x", "filter"},
    {"search-check", "search"},
    {"zoom-in", "search"},
    {"copy-check", "copy"},
    {"clipboard", "copy"},
    {"clipboard-list", "copy"},
    {"scissors", "edit"},
    {"brush", "edit"},
    {"palette", "edit"},
    {"image", "square"},
    {"images", "square"},
    {"camera", "eye"},
    {"video", "play"},
    {"music", "activity"},
    {"mic", "activity"},
    {"headphones", "activity"},
    {"volume", "activity"},
    {"bell-ring", "bell"},
    {"notification", "bell"},
    {"megaphone", "bell"},
    {"printer", "file-text"},
    {"scan", "search"},
    {"qr-code", "square"},
    {"fingerprint-scan", "shield"},
    {"log-in", "arrow-right"},
    {"log-out", "arrow-right"},
    {"sign-in", "arrow-right"},
    {"chevrons-left", "chevron-left"},
    {"chevrons-up", "chevron-up"},
    {"chevrons-down", "chevron-down"},
    {"arrow-left", "arrow-right"},
    {"arrow-up-circle", "arrow-up"},
    {"arrow-down-circle", "arrow-down"},
    {"sync", "refresh"},
    {"history", "clock"},
    {"hourglass", "clock"},
    {"alarm-clock", "clock"},
    {"stopwatch", "clock"},
};

std::string resolveNormalized(const std::string& input) {
  const std::string name = normalize(input);
  if (name.empty()) return std::string();
  if (findIcon(name)) return name;
  for (const auto& alias : kAliases)
    if (name == alias.alias) return alias.target;
  // Trim a numeric suffix ("star-2" -> "star").
  if (name.size() > 2) {
    const size_t dash = name.rfind('-');
    if (dash != std::string::npos && dash + 1 < name.size()) {
      bool numeric = true;
      for (size_t i = dash + 1; i < name.size(); i++)
        if (name[i] < '0' || name[i] > '9') numeric = false;
      if (numeric) {
        const std::string base = name.substr(0, dash);
        if (findIcon(base)) return base;
      }
    }
  }
  return std::string();
}

} // namespace

bool hasIcon(const std::string& name) { return !resolveNormalized(name).empty(); }

std::string resolveIconName(const std::string& name, const std::string& category) {
  const std::string resolved = resolveNormalized(name);
  if (!resolved.empty()) return resolved;
  if (!category.empty()) {
    const std::string byCategory = resolveNormalized(categoryIcon(category));
    if (!byCategory.empty()) return byCategory;
  }
  return "circle";
}

std::string drawIcon(ImDrawList* draw, const std::string& name, ImVec2 center, float size,
                     ImU32 color, float thickness) {
  if (!draw || size <= 0.0f) return name;
  // Resolve aliases and numeric suffixes here too, so direct drawIcon() callers get the
  // same icon a component would from resolveIconName().
  const std::string resolved = resolveNormalized(name);
  const IconDef* icon = resolved.empty() ? nullptr : findIcon(resolved);
  if (!icon) return std::string();
  Pen pen;
  pen.draw = draw;
  pen.origin = center;
  pen.size = size;
  pen.color = color;
  pen.thickness = thickness > 0.0f ? thickness : std::max(1.35f, size * 0.085f);
  icon->draw(pen);
  return resolved;
}

const std::vector<std::string>& iconNames() {
  static const std::vector<std::string> names = [] {
    std::vector<std::string> out;
    out.reserve(kIconCount);
    for (int i = 0; i < kIconCount; i++) out.emplace_back(kIcons[i].name);
    return out;
  }();
  return names;
}

const char* categoryIcon(const std::string& category) {
  static const std::map<std::string, const char*> categories = {
      {"action", "zap"},        {"actions", "zap"},       {"alert", "alert-triangle"},
      {"analytics", "trending-up"}, {"arrow", "arrow-right"}, {"arrows", "arrow-right"},
      {"award", "star"},         {"banking", "dollar-sign"}, {"book", "file-text"},
      {"brand", "sparkles"},     {"business", "building"}, {"calendar", "calendar"},
      {"chart", "bar-chart"},    {"charts", "bar-chart"},  {"chat", "send"},
      {"check", "circle-check"}, {"code", "file-code"},    {"commerce", "credit-card"},
      {"communication", "mail"}, {"company", "building"},  {"content", "file-text"},
      {"data", "database"},      {"date", "calendar"},     {"design", "edit"},
      {"document", "file-text"}, {"documents", "file-text"}, {"download", "download"},
      {"edit", "edit"},          {"education", "file-text"}, {"energy", "zap"},
      {"error", "alert-triangle"}, {"event", "calendar"},  {"file", "file-text"},
      {"files", "file-text"},    {"finance", "dollar-sign"}, {"flame", "flame"},
      {"food", "flame"},         {"growth", "trending-up"}, {"health", "heart"},
      {"heart", "heart"},        {"home", "home"},         {"icon", "circle"},
      {"image", "square"},       {"info", "info"},         {"integration", "server"},
      {"key", "lock"},           {"layout", "square"},     {"link", "external-link"},
      {"list", "menu"},          {"lock", "lock"},         {"login", "arrow-right"},
      {"mail", "mail"},          {"map", "map-pin"},       {"media", "play"},
      {"medical", "heart"},      {"metric", "trending-up"}, {"metrics", "trending-up"},
      {"money", "dollar-sign"},  {"music", "activity"},    {"navigation", "map-pin"},
      {"network", "globe"},      {"notification", "bell"}, {"notifications", "bell"},
      {"package", "package"},    {"payment", "credit-card"}, {"people", "user"},
      {"performance", "activity"}, {"person", "user"},     {"phone", "phone"},
      {"place", "map-pin"},      {"plane", "plane"},       {"play", "play"},
      {"product", "package"},    {"profile", "user"},      {"purchase", "credit-card"},
      {"receipt", "receipt"},    {"refresh", "refresh"},   {"report", "file-text"},
      {"reports", "file-text"},  {"sale", "dollar-sign"},  {"search", "search"},
      {"security", "shield"},    {"send", "send"},         {"server", "server"},
      {"settings", "settings"},  {"shield", "shield"},     {"shipping", "truck"},
      {"shopping", "credit-card"}, {"star", "star"},       {"status", "info"},
      {"store", "building"},     {"sum", "dollar-sign"},   {"support", "info"},
      {"tag", "receipt"},        {"team", "users"},        {"teams", "users"},
      {"temperature", "flame"},  {"time", "clock"},        {"timer", "clock"},
      {"train", "train"},        {"travel", "plane"},      {"trend", "trending-up"},
      {"trending", "trending-up"}, {"upload", "upload"},   {"user", "user"},
      {"users", "users"},        {"weather", "sun"},       {"web", "globe"},
      {"zap", "zap"},
  };
  std::string key = normalize(category);
  auto it = categories.find(key);
  if (it != categories.end()) return it->second;
  return "circle";
}

} // namespace openui::imgui_ui
