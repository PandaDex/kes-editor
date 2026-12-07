#include "tools/BuiltinTools.h"
#include "core/EditorContext.h"
#include "core/ModelCache.h"
#include "entities/EntityDefs.h"
#include "render/Batch.h"
#include "render/Viewport.h"
#include "ui/KesStyle.h"
#include <QButtonGroup>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLineF>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <algorithm>
#include <functional>
#include <limits>
#include <memory>
#include <QVBoxLayout>

namespace
{
    const QColor kOrange(245, 181, 74); // kes::style accent
    const QColor kAxisColors[3] = { QColor(235, 70, 70), QColor(80, 210, 80), QColor(80, 130, 245) };
    const QVector3D kAxisDirs[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    constexpr float kPi = 3.14159265358979f;
    // Gizmo handle ids: 0..2 are the X/Y/Z axes (or rings when rotating).
    constexpr int kUniformHandle = 3; // centre: uniform scale, or free move in the view plane
    constexpr int kPlaneHandle = 4; // 4..6: two-axis handle of the plane whose normal is axis (id - 4)
    constexpr int kScreenRing = 7; // rotation around the view direction
    const QColor kHighlight(255, 235, 90);
    constexpr float kPlaneLo = 0.22f, kPlaneHi = 0.42f; // move plane square, in gizmo lengths
    constexpr float kScalePlaneLo = 0.36f, kScalePlaneHi = 0.54f; // scale plane band (u + v), in gizmo lengths
    constexpr float kScreenRingScale = 1.2f;
    constexpr int kRingSegments = 64;

    QString formatScaleValue(float v)
    {
        return QString::number(double(std::round(v * 10000.f) / 10000.f), 'g', 7);
    }

    // Point entities don't change size through their origin: scale the class's Scale key instead.
    // A vector Scale is in model space, so a world axis scales the model axis closest to it.
    const PropertyDef* scaleProperty(const ClassDef* def)
    {
        const PropertyDef* prop = nullptr;
        if (def)
            for (const PropertyDef& p : def->props)
                if (p.key.compare(QLatin1String("Scale"), Qt::CaseInsensitive) == 0)
                    prop = &p;
        return prop;
    }

    void scalePointEntity(MapObject& o, const ClassDef* def, int axis, float factor)
    {
        const PropertyDef* prop = scaleProperty(def);
        if (!prop)
            return;
        QString key = prop->key;
        for (auto it = o.kv.cbegin(); it != o.kv.cend(); ++it)
            if (it.key().compare(key, Qt::CaseInsensitive) == 0)
                key = it.key();
        const QString current = o.kv.value(key, prop->defaultValue).trimmed();
        if (prop->type == PropType::Float)
        {
            bool ok = false;
            float v = current.toFloat(&ok);
            o.kv[key] = formatScaleValue((ok ? v : 1.f) * factor);
            return;
        }
        QVector3D s = parseScale(current.isEmpty() ? QStringLiteral("1") : current);
        if (axis == kUniformHandle)
        {
            s *= factor;
        }
        else
        {
            MapObject unscaled = o;
            unscaled.origin = {};
            unscaled.kv.remove(key);
            const QMatrix4x4 placement = ModelCache::placement(unscaled);
            int best = 0;
            float bestDot = -1.f;
            for (int i = 0; i < 3; ++i)
            {
                const float d = std::abs(QVector3D::dotProduct(placement.mapVector(kAxisDirs[i]).normalized(), kAxisDirs[axis]));
                if (d > bestDot)
                {
                    bestDot = d;
                    best = i;
                }
            }
            s[best] *= factor;
        }
        o.kv[key] = QString("%1 %2 %3").arg(formatScaleValue(s.x()), formatScaleValue(s.y()), formatScaleValue(s.z()));
    }

    void gizmoPlaneBasis(int axis, QVector3D& u, QVector3D& v)
    {
        static const QVector3D bases[3][2] = {
            { { 0, 1, 0 }, { 0, 0, 1 } },
            { { 0, 0, 1 }, { 1, 0, 0 } },
            { { 1, 0, 0 }, { 0, 1, 0 } }
        };
        u = bases[axis][0];
        v = bases[axis][1];
    }

    QVector3D viewDirection(const Camera& cam, const QVector3D& at)
    {
        const QVector3D d = at - cam.pos;
        return d.lengthSquared() > 1e-6f ? d.normalized() : cam.forward();
    }

    // Two unit vectors spanning the plane perpendicular to n.
    void perpendicularBasis(const QVector3D& n, QVector3D& u, QVector3D& v)
    {
        u = QVector3D::crossProduct(n, QVector3D(0, 0, 1));
        if (u.lengthSquared() < 1e-6f)
            u = QVector3D::crossProduct(n, QVector3D(1, 0, 0));
        u.normalize();
        v = QVector3D::crossProduct(u, n).normalized();
    }

    void ringBasis(const Camera& cam, const QVector3D& center, int handle, QVector3D& u, QVector3D& v)
    {
        if (handle == kScreenRing)
            perpendicularBasis(viewDirection(cam, center), u, v);
        else
            gizmoPlaneBasis(handle, u, v);
    }

    // An axis pointing at the camera, or a plane seen edge-on, can't be dragged sensibly: hide it.
    bool axisUsable(const QVector3D& view, int axis)
    {
        return std::abs(QVector3D::dotProduct(kAxisDirs[axis], view)) < 0.985f;
    }
    bool planeUsable(const QVector3D& view, int axis)
    {
        return std::abs(QVector3D::dotProduct(kAxisDirs[axis], view)) > 0.2f;
    }

    bool insidePlaneHandle(bool scale, float a, float b)
    {
        if (scale)
            return a >= 0.f && b >= 0.f && a + b >= kScalePlaneLo && a + b <= kScalePlaneHi;
        return a >= kPlaneLo && a <= kPlaneHi && b >= kPlaneLo && b <= kPlaneHi;
    }

    QColor withAlpha(QColor c, int alpha)
    {
        c.setAlpha(alpha);
        return c;
    }

    // A line drawn as a camera-facing quad, so gizmo parts have real thickness.
    void strip(Batch& b, const Camera& cam, const QVector3D& a, const QVector3D& c, float pixels, const QColor& col)
    {
        const QVector3D mid = (a + c) * 0.5f;
        QVector3D side = QVector3D::crossProduct(c - a, viewDirection(cam, mid));
        if (side.lengthSquared() < 1e-12f)
            return;
        side = side.normalized() * (cam.unitsPerPixel(mid) * pixels * 0.5f);
        b.quad(a - side, a + side, c + side, c - side, col, true, 1.f);
    }

    // Overlay geometry has no depth test, so faces turned away from the camera are emitted first.
    struct GizmoMesh
    {
        struct Tri
        {
            QVector3D a, b, c;
            QColor col;
            float shade;
            bool front;
        };
        const Camera& cam;
        QVector<Tri> tris;

        void add(const QVector3D& a, const QVector3D& b, const QVector3D& c, const QColor& col, const QVector3D& normal)
        {
            const bool front = QVector3D::dotProduct(normal, viewDirection(cam, (a + b + c) / 3.f)) < 0.f;
            tris.push_back({ a, b, c, col, Batch::faceShade(normal), front });
        }
        void cone(const QVector3D& base, const QVector3D& tip, float radius, const QColor& col)
        {
            const QVector3D axis = (tip - base).normalized();
            const float height = (tip - base).length();
            QVector3D u, v;
            perpendicularBasis(axis, u, v);
            constexpr int kSegments = 16;
            for (int i = 0; i < kSegments; ++i)
            {
                const float a0 = 2.f * kPi * i / kSegments, a1 = 2.f * kPi * (i + 1) / kSegments;
                const QVector3D r0 = u * std::cos(a0) + v * std::sin(a0), r1 = u * std::cos(a1) + v * std::sin(a1);
                const QVector3D p0 = base + r0 * radius, p1 = base + r1 * radius;
                const QVector3D radial = (r0 + r1).normalized();
                add(tip, p0, p1, col, (radial * height + axis * radius).normalized());
                add(base, p1, p0, col, -axis);
            }
        }
        void cube(const QVector3D& center, float half, const QColor& col)
        {
            for (int axis = 0; axis < 3; ++axis)
            {
                QVector3D u, v;
                gizmoPlaneBasis(axis, u, v);
                for (float sign : { -1.f, 1.f })
                {
                    const QVector3D n = kAxisDirs[axis] * sign;
                    const QVector3D f = center + n * half;
                    const QVector3D p00 = f - (u + v) * half, p10 = f + (u - v) * half;
                    const QVector3D p11 = f + (u + v) * half, p01 = f + (v - u) * half;
                    add(p00, p10, p11, col, n);
                    add(p00, p11, p01, col, n);
                }
            }
        }
        void flush(Batch& b)
        {
            for (bool pass : { false, true })
                for (const Tri& t : tris)
                    if (t.front == pass)
                        b.tri(t.a, t.b, t.c, t.col, true, t.shade);
            tris.clear();
        }
    };

    // Flat disc facing the camera.
    void disc(Batch& b, const Camera& cam, const QVector3D& center, float radius, const QColor& col)
    {
        QVector3D u, v;
        perpendicularBasis(viewDirection(cam, center), u, v);
        constexpr int kSegments = 20;
        for (int i = 0; i < kSegments; ++i)
        {
            const float a0 = 2.f * kPi * i / kSegments, a1 = 2.f * kPi * (i + 1) / kSegments;
            b.tri(center, center + (u * std::cos(a0) + v * std::sin(a0)) * radius,
                center + (u * std::cos(a1) + v * std::sin(a1)) * radius, col, true);
        }
    }

    float pointSegmentDistance(const QPointF& p, const QPointF& a, const QPointF& b)
    {
        const QPointF ab = b - a;
        const float lengthSquared = float(ab.x() * ab.x() + ab.y() * ab.y());
        const float t = lengthSquared > 0.f
            ? std::clamp(float(((p.x() - a.x()) * ab.x() + (p.y() - a.y()) * ab.y()) / lengthSquared), 0.f, 1.f)
            : 0.f;
        const QPointF nearest = a + ab * t;
        return float(std::hypot(p.x() - nearest.x(), p.y() - nearest.y()));
    }

    void marker(Batch& b, Viewport* vp, const QVector3D& p, float pixels, const QColor& c)
    {
        const float h = vp->camera().unitsPerPixel(p) * pixels;
        b.solidBox(AABB(p - QVector3D(h, h, h), p + QVector3D(h, h, h)), c, true);
    }

    void circleMarker(Batch& b, Viewport* vp, const QVector3D& p, float pixels, const QColor& c)
    {
        const Camera& cam = vp->camera();
        const float r = cam.unitsPerPixel(p) * pixels;
        QVector3D u, v;
        u[cam.axisH()] = 1.f;
        v[cam.axisV()] = 1.f;
        QVector3D prev = p + u * r;
        for (int i = 1; i <= 16; ++i)
        {
            const float a = 2.f * kPi * i / 16.f;
            const QVector3D cur = p + (u * std::cos(a) + v * std::sin(a)) * r;
            b.line(prev, cur, c, true);
            prev = cur;
        }
    }

    void drawLabel(QPainter& p, const QPointF& at, const QString& text)
    {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        const QFontMetrics fm(p.font());
        const QRectF r(at.x(), at.y(), fm.horizontalAdvance(text) + 12, fm.height() + 6);
        p.setPen(QPen(QColor(245, 181, 74, 170), 1));
        p.setBrush(QColor(11, 13, 18, 215));
        p.drawRoundedRect(r, 4, 4);
        p.setPen(QColor(244, 245, 247));
        p.drawText(r, Qt::AlignCenter, text);
        p.restore();
    }
}

SelectTool::SelectTool(EditorContext* ctx) : Tool(ctx) {}

void SelectTool::deactivate()
{
    cancelDrag();
    m_handleHover = m_toolbarHover = -1;
}

bool SelectTool::hasHandles(const MapObject& o) const
{
    if (o.solid)
        return true;
    return !o.classname.isEmpty() && scaleProperty(m_ctx->registry()->resolved(o.classname));
}

AABB SelectTool::handleBounds(const MapObject& o) const
{
    if (!o.solid)
    {
        const ClassDef* def = o.classname.isEmpty() ? nullptr : m_ctx->registry()->resolved(o.classname);
        if (const ModelAsset* model = m_ctx->models()->find(objectValue(o, "Model", def ? def->model : QString()).trimmed()))
        {
            const AABB b = ModelCache::worldBounds(*model, ModelCache::placement(o));
            if (b.valid())
                return b;
        }
    }
    return o.worldBounds();
}

AABB SelectTool::handleSelectionBounds() const
{
    AABB b;
    for (ObjectId id : m_ctx->doc()->selection())
    {
        const MapObject* o = m_ctx->doc()->find(id);
        if (o && m_ctx->doc()->isVisible(*o) && hasHandles(*o))
            b.expand(handleBounds(*o));
    }
    return b;
}

// Handles: idx = (hx+1)*3 + (hy+1) with hx,hy in {-1,0,1}; idx 4 is the centre (unused).
QPointF SelectTool::handleScreenPos(Viewport* vp, int idx, const AABB& b, QVector3D* worldOut) const
{
    const Camera& cam = vp->camera();
    const int hx = idx / 3 - 1, hy = idx % 3 - 1;
    QVector3D w = b.center();
    w[cam.axisH()] = hx < 0 ? b.mn[cam.axisH()] : hx > 0 ? b.mx[cam.axisH()]
                                                         : w[cam.axisH()];
    w[cam.axisV()] = hy < 0 ? b.mn[cam.axisV()] : hy > 0 ? b.mx[cam.axisV()]
                                                         : w[cam.axisV()];
    if (worldOut)
        *worldOut = w;
    QPointF s;
    cam.project(w, s);
    return s;
}

int SelectTool::hitHandle(Viewport* vp, const QPointF& p) const
{
    const AABB b = handleSelectionBounds();
    if (!vp->isOrtho() || !b.valid())
        return -1;
    for (int i = 0; i < 9; ++i)
    {
        if (i == 4 || (m_rotateHandles && (i % 2 == 1)))
            continue; // rotate mode only uses the corners
        const QPointF s = handleScreenPos(vp, i, b);
        if (std::abs(s.x() - p.x()) <= 7 && std::abs(s.y() - p.y()) <= 7)
            return i;
    }
    return -1;
}

float SelectTool::gizmoLength(Viewport* vp, const QVector3D& c) const
{
    return vp->camera().unitsPerPixel(c) * 95.f;
}

// The gizmo follows the selection while it is dragged; rotation keeps its pivot so the rings don't wobble.
QVector3D SelectTool::gizmoDisplayCenter() const
{
    if (m_mode == Mode::Gizmo)
        return m_gizmoCenter + m_gizmoOffset;
    return m_ctx->doc()->selectionBounds().center();
}

QRectF SelectTool::gizmoToolbarButtonRect(Viewport* vp, int index) const
{
    constexpr qreal buttonWidth = 30.0;
    constexpr qreal buttonHeight = 30.0;
    constexpr qreal gap = 3.0;
    constexpr qreal margin = 10.0;
    constexpr qreal totalWidth = buttonWidth * 3.0 + gap * 2.0;
    return QRectF(vp->width() - margin - totalWidth + index * (buttonWidth + gap),
        vp->height() - margin - buttonHeight, buttonWidth, buttonHeight);
}

int SelectTool::hitGizmoToolbar(Viewport* vp, const QPointF& position) const
{
    if (vp->isOrtho())
        return -1;
    for (int i = 0; i < 3; ++i)
        if (gizmoToolbarButtonRect(vp, i).contains(position))
            return i;
    return -1;
}

// Parameter along line (center + axis*t) closest to the mouse ray.
bool SelectTool::axisParam(Viewport* vp, const QPointF& p, const QVector3D& center, int axis, float& t) const
{
    const Ray r = vp->camera().ray(p);
    const QVector3D u = kAxisDirs[axis];
    const QVector3D w0 = r.origin - center;
    const float b = QVector3D::dotProduct(r.dir, u), d = QVector3D::dotProduct(r.dir, w0), e = QVector3D::dotProduct(u, w0);
    const float denom = 1.f - b * b;
    if (std::abs(denom) < 1e-5f)
        return false;
    t = (e - b * d) / denom;
    return true;
}

bool SelectTool::planeHit(Viewport* vp, const QPointF& p, const QVector3D& center, const QVector3D& normal, QVector3D& out) const
{
    const Ray ray = vp->camera().ray(p);
    const float denominator = QVector3D::dotProduct(ray.dir, normal);
    if (std::abs(denominator) < 1e-5f)
        return false;
    const float t = QVector3D::dotProduct(center - ray.origin, normal) / denominator;
    if (t < 0.f)
        return false;
    out = ray.origin + ray.dir * t;
    return true;
}

bool SelectTool::rotationVector(Viewport* vp, const QPointF& p, const QVector3D& center, const QVector3D& normal, QVector3D& vector) const
{
    QVector3D hit;
    if (!planeHit(vp, p, center, normal, hit))
        return false;
    vector = hit - center;
    if (vector.lengthSquared() < 1e-6f)
        return false;
    vector.normalize();
    return true;
}

int SelectTool::hitGizmo(Viewport* vp, const QPointF& p) const
{
    if (vp->isOrtho() || m_ctx->doc()->selection().isEmpty())
        return -1;
    const Camera& cam = vp->camera();
    const QVector3D c = m_ctx->doc()->selectionBounds().center();
    const float L = gizmoLength(vp, c);
    const QVector3D view = viewDirection(cam, c);
    QPointF centre;
    if (!cam.project(c, centre))
        return -1;

    int best = -1;
    float bestDistance = 8.f;
    if (m_gizmoMode == GizmoMode::Rotate)
    {
        auto testRing = [&](int handle, float radius)
        {
            QVector3D u, v;
            ringBasis(cam, c, handle, u, v);
            QVector3D previousWorld = c + u * radius;
            QPointF previous;
            bool havePrevious = cam.project(previousWorld, previous);
            for (int segment = 1; segment <= kRingSegments; ++segment)
            {
                const float angle = 2.f * kPi * segment / kRingSegments;
                const QVector3D currentWorld = c + (u * std::cos(angle) + v * std::sin(angle)) * radius;
                QPointF current;
                const bool projected = cam.project(currentWorld, current);
                if (havePrevious && projected)
                {
                    float distance = pointSegmentDistance(p, previous, current);
                    // the far half of a ring sits behind the near halves of the others
                    if (handle != kScreenRing && QVector3D::dotProduct((previousWorld + currentWorld) * 0.5f - c, view) > 0.f)
                        distance += 4.f;
                    if (distance < bestDistance)
                    {
                        bestDistance = distance;
                        best = handle;
                    }
                }
                previous = current;
                previousWorld = currentWorld;
                havePrevious = projected;
            }
        };
        for (int axis = 0; axis < 3; ++axis)
            testRing(axis, L);
        testRing(kScreenRing, L * kScreenRingScale);
        return best;
    }

    if (std::hypot(centre.x() - p.x(), centre.y() - p.y()) <= 10.0)
        return kUniformHandle;
    for (int axis = 0; axis < 3; ++axis)
    {
        if (!axisUsable(view, axis))
            continue;
        QPointF a, b;
        if (!cam.project(c + kAxisDirs[axis] * (L * 0.1f), a) || !cam.project(c + kAxisDirs[axis] * L, b))
            continue;
        const float distance = pointSegmentDistance(p, a, b);
        if (distance < bestDistance)
        {
            bestDistance = distance;
            best = axis;
        }
    }
    if (best >= 0)
        return best;
    for (int axis = 0; axis < 3; ++axis)
    {
        if (!planeUsable(view, axis))
            continue;
        QVector3D hit, u, v;
        if (!planeHit(vp, p, c, kAxisDirs[axis], hit))
            continue;
        gizmoPlaneBasis(axis, u, v);
        const QVector3D local = (hit - c) / L;
        if (insidePlaneHandle(m_gizmoMode == GizmoMode::Scale, QVector3D::dotProduct(local, u), QVector3D::dotProduct(local, v)))
            return kPlaneHandle + axis;
    }
    return -1;
}

void SelectTool::setGizmoMode(GizmoMode mode)
{
    if (m_gizmoMode == mode)
        return;
    m_gizmoMode = mode;
    m_handleHover = -1;
    for (Viewport* v : m_ctx->viewports())
        v->update();
}

void SelectTool::captureBefore()
{
    m_before.clear();
    for (ObjectId id : m_ctx->doc()->selectionList())
        if (const MapObject* o = m_ctx->doc()->find(id))
            m_before.push_back(*o);
}

void SelectTool::cancelDrag()
{
    if (m_mode == Mode::Move || m_mode == Mode::Resize || m_mode == Mode::Gizmo || m_mode == Mode::Rotate2D)
    {
        if (m_moved && !m_before.isEmpty())
            m_ctx->doc()->previewReplace(m_before);
    }
    m_mode = Mode::None;
    m_moved = false;
    m_before.clear();
    for (Viewport* v : m_ctx->viewports())
        v->update();
}

void SelectTool::beginMove(Viewport* vp, const QPointF& p)
{
    MapDocument* doc = m_ctx->doc();
    captureBefore();
    const Camera& cam = vp->camera();
    const float planeVal = vp->isOrtho() ? 0.f : doc->selectionBounds().center().z();
    if (!vp->planePoint(p, vp->isOrtho() ? cam.axisD() : 2, planeVal, m_startPt))
        return;
    m_mode = Mode::Move;
    m_vp = vp;
}

void SelectTool::applyGizmoMove(const QVector3D& delta)
{
    m_gizmoOffset = delta;
    applyDelta(delta);
}

void SelectTool::applyDelta(const QVector3D& delta)
{
    QVector<MapObject> after = m_before;
    for (MapObject& o : after)
        o.origin += delta;
    m_ctx->doc()->previewReplace(after);
}

void SelectTool::applyResize(Viewport* vp, const QPointF& p)
{
    const Camera& cam = vp->camera();
    const int h = cam.axisH(), v = cam.axisV();
    QVector3D cur;
    if (!vp->planePoint(p, cam.axisD(), 0.f, cur))
        return;
    const int hx = m_handle / 3 - 1, hy = m_handle % 3 - 1;
    const float minSize = m_ctx->snapEnabled() ? float(m_ctx->gridSize()) : 1.f;
    AABB nb = m_startBounds;
    auto edit = [&](int axis, int dir)
    {
        if (dir == 0)
            return;
        const float val = m_ctx->snap(cur[axis]);
        if (dir < 0)
            nb.mn[axis] = std::min(val, nb.mx[axis] - minSize);
        else
            nb.mx[axis] = std::max(val, nb.mn[axis] + minSize);
    };
    edit(h, hx);
    edit(v, hy);

    QVector<MapObject> after = m_before;
    for (MapObject& o : after)
    {
        if (!hasHandles(o))
            continue;
        if (!o.solid)
        {
            const ClassDef* def = m_ctx->registry()->resolved(o.classname);
            float factors[2] = { 1.f, 1.f };
            for (int i = 0; i < 2; ++i)
            {
                const int axis = i == 0 ? h : v;
                const float oldS = m_startBounds.mx[axis] - m_startBounds.mn[axis];
                if (oldS < 1e-4f)
                    continue;
                const float newS = nb.mx[axis] - nb.mn[axis];
                o.origin[axis] = nb.mn[axis] + (o.origin[axis] - m_startBounds.mn[axis]) / oldS * newS;
                factors[i] = newS / oldS;
            }
            const PropertyDef* prop = scaleProperty(def);
            if (prop && prop->type == PropType::Float)
            {
                // a single number can't stretch one axis: use the larger change
                const float f = std::abs(factors[0] - 1.f) >= std::abs(factors[1] - 1.f) ? factors[0] : factors[1];
                if (std::abs(f - 1.f) > 1e-5f)
                    scalePointEntity(o, def, kUniformHandle, f);
            }
            else
            {
                for (int i = 0; i < 2; ++i)
                    if (std::abs(factors[i] - 1.f) > 1e-5f)
                        scalePointEntity(o, def, i == 0 ? h : v, factors[i]);
            }
            continue;
        }
        AABB b = o.worldBounds();
        for (int axis : { h, v })
        {
            const float oldS = m_startBounds.mx[axis] - m_startBounds.mn[axis];
            if (oldS < 1e-4f)
                continue;
            const float newS = nb.mx[axis] - nb.mn[axis];
            auto map = [&](float x)
            { return nb.mn[axis] + (x - m_startBounds.mn[axis]) / oldS * newS; };
            const float a = map(b.mn[axis]), c = map(b.mx[axis]);
            b.mn[axis] = a;
            b.mx[axis] = c;
        }
        o.setWorldBounds(b);
    }
    m_ctx->doc()->previewReplace(after);
}

float SelectTool::axisScaleFactor(float delta) const
{
    float factor = std::max(0.05f, 1.f + delta / gizmoLength(m_vp, m_gizmoCenter));
    if (!m_ctx->snapEnabled())
        return factor;
    // Keep solids' size on the grid along the scaled axis (the largest one for uniform scale);
    // point entities alone snap to 0.1 steps.
    AABB solids;
    for (const MapObject& o : m_before)
        if (o.solid)
            solids.expand(o.worldBounds());
    if (solids.valid())
    {
        const QVector3D size = solids.size();
        float s = std::max({ size.x(), size.y(), size.z() });
        if (m_axis < 3)
            s = size[m_axis];
        else if (m_axis >= kPlaneHandle)
            s = std::max(size[(m_axis - kPlaneHandle + 1) % 3], size[(m_axis - kPlaneHandle + 2) % 3]);
        if (s > 1e-3f)
            return std::max(float(m_ctx->gridSize()), m_ctx->snap(s * factor)) / s;
    }
    return std::max(0.1f, std::round(factor * 10.f) / 10.f);
}

QVector3D SelectTool::scaleVector(float factor) const
{
    QVector3D s(factor, factor, factor);
    if (m_axis < 3)
    {
        s = QVector3D(1, 1, 1);
        s[m_axis] = factor;
    }
    else if (m_axis >= kPlaneHandle)
    {
        s[m_axis - kPlaneHandle] = 1.f;
    }
    return s;
}

void SelectTool::applyScale(float factor)
{
    m_scaleFactor = factor;
    const QVector3D s = scaleVector(factor);
    QMatrix4x4 m;
    m.translate(m_gizmoCenter);
    m.scale(s);
    m.translate(-m_gizmoCenter);
    QVector<MapObject> after = m_before;
    for (MapObject& o : after)
    {
        o.transformWorld(m);
        if (o.solid)
            continue;
        const ClassDef* def = o.classname.isEmpty() ? nullptr : m_ctx->registry()->resolved(o.classname);
        const PropertyDef* prop = scaleProperty(def);
        if (!prop)
            continue;
        if (m_axis < 3 || m_axis == kUniformHandle || prop->type == PropType::Float)
        {
            // a single number scales once, whatever the handle
            scalePointEntity(o, def, m_axis < 3 ? m_axis : kUniformHandle, factor);
            continue;
        }
        for (int axis = 0; axis < 3; ++axis)
            if (s[axis] != 1.f)
                scalePointEntity(o, def, axis, factor);
    }
    m_ctx->doc()->previewReplace(after);
}

void SelectTool::applyRotation(const QVector3D& axis, float radians)
{
    if (m_ctx->snapEnabled())
    {
        constexpr float increment = 15.f * kPi / 180.f;
        radians = std::round(radians / increment) * increment;
    }
    m_rotationApplied = radians;
    QMatrix4x4 m;
    m.translate(m_gizmoCenter);
    m.rotate(radians * 180.f / kPi, axis);
    m.translate(-m_gizmoCenter);
    QVector<MapObject> after = m_before;
    if (std::abs(radians) > 1e-6f)
    {
        for (MapObject& o : after)
        {
            o.transformWorld(m);
            if (!o.solid)
                o.angles = MapOps::rotateAngles(o.angles, m);
        }
    }
    m_ctx->doc()->previewReplace(after);
}

void SelectTool::mousePress(Viewport* vp, QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const int toolbarButton = hitGizmoToolbar(vp, e->position());
    if (toolbarButton >= 0)
    {
        setGizmoMode(static_cast<GizmoMode>(toolbarButton));
        return;
    }
    MapDocument* doc = m_ctx->doc();
    m_press = m_cur = e->pos();
    m_moved = false;
    m_mode = Mode::None;
    m_vp = vp;
    m_toggle = e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier);
    m_wasSelected = false;

    if (vp->isOrtho())
    {
        const int h = hitHandle(vp, e->position());
        if (h >= 0)
        {
            m_handle = h;
            m_startBounds = handleSelectionBounds();
            captureBefore();
            if (m_rotateHandles)
            {
                m_gizmoCenter = m_startBounds.center();
                if (!vp->planePoint(e->position(), vp->camera().axisD(), m_gizmoCenter[vp->camera().axisD()], m_startPt))
                    return;
                m_mode = Mode::Rotate2D;
            }
            else
            {
                m_mode = Mode::Resize;
            }
            return;
        }
    }
    else
    {
        const int handle = hitGizmo(vp, e->position());
        if (handle >= 0)
        {
            const Camera& cam = vp->camera();
            m_axis = handle;
            m_gizmoCenter = doc->selectionBounds().center();
            m_gizmoOffset = QVector3D();
            m_scaleFactor = 1.f;
            m_rotationApplied = 0.f;
            m_rotationAccumulated = 0.f;
            const QVector3D view = viewDirection(cam, m_gizmoCenter);
            if (m_gizmoMode == GizmoMode::Rotate)
            {
                m_dragNormal = handle == kScreenRing ? -view : kAxisDirs[handle];
                m_rotationScreen = std::abs(QVector3D::dotProduct(m_dragNormal, view)) < 0.3f;
                if (m_rotationScreen)
                {
                    // Grab the ring point nearest the cursor and turn drags along its screen tangent into angle.
                    const float L = gizmoLength(vp, m_gizmoCenter) * (handle == kScreenRing ? kScreenRingScale : 1.f);
                    QVector3D u, v, grab;
                    ringBasis(cam, m_gizmoCenter, handle, u, v);
                    float nearest = std::numeric_limits<float>::max();
                    for (int segment = 0; segment < kRingSegments; ++segment)
                    {
                        const float angle = 2.f * kPi * segment / kRingSegments;
                        const QVector3D point = m_gizmoCenter + (u * std::cos(angle) + v * std::sin(angle)) * L;
                        QPointF s;
                        if (!cam.project(point, s))
                            continue;
                        const float d = float(std::hypot(s.x() - e->position().x(), s.y() - e->position().y()));
                        if (d < nearest)
                        {
                            nearest = d;
                            grab = point;
                        }
                    }
                    const QVector3D tangent = QVector3D::crossProduct(m_dragNormal, grab - m_gizmoCenter).normalized();
                    QPointF a, b;
                    if (nearest == std::numeric_limits<float>::max() || !cam.project(grab, a) || !cam.project(grab + tangent * (L * 0.2f), b))
                        return;
                    const QPointF screenTangent = b - a;
                    const qreal length = std::hypot(screenTangent.x(), screenTangent.y());
                    if (length < 1e-3)
                        return;
                    m_rotationTangent = screenTangent / length;
                    m_rotationPixels = std::max(1.f, L / cam.unitsPerPixel(m_gizmoCenter));
                    m_rotationRef = (grab - m_gizmoCenter).normalized();
                }
                else
                {
                    if (!rotationVector(vp, e->position(), m_gizmoCenter, m_dragNormal, m_rotationStart))
                        return;
                    m_rotationRef = m_rotationStart;
                }
            }
            else if (handle < 3)
            {
                if (!axisParam(vp, e->position(), m_gizmoCenter, handle, m_axisStart))
                    return;
            }
            else if (handle >= kPlaneHandle || m_gizmoMode == GizmoMode::Move)
            {
                m_dragNormal = handle >= kPlaneHandle ? kAxisDirs[handle - kPlaneHandle] : view;
                if (!planeHit(vp, e->position(), m_gizmoCenter, m_dragNormal, m_planeStart))
                    return;
            }
            captureBefore();
            m_mode = Mode::Gizmo;
            return;
        }
    }

    const ObjectId id = vp->pickObject(e->position());
    if (id)
    {
        QSet<ObjectId> s = doc->selection();
        if (m_toggle)
        {
            if (s.contains(id))
            {
                s.remove(id);
                doc->setSelection(s);
                return;
            }
            s.insert(id);
        }
        else if (!s.contains(id))
        {
            s = { id };
            m_rotateHandles = false;
        }
        else
        {
            m_wasSelected = true;
        }
        doc->setSelection(s);
        beginMove(vp, e->position());
    }
    else
    {
        m_mode = Mode::Marquee;
    }
}

void SelectTool::mouseMove(Viewport* vp, QMouseEvent* e)
{
    if (!(e->buttons() & Qt::LeftButton) || m_mode == Mode::None)
    {
        if (vp->isOrtho())
        {
            const int h = hitHandle(vp, e->position());
            if (h < 0)
                vp->unsetCursor();
            else if (m_rotateHandles)
                vp->setCursor(Qt::CrossCursor);
            else
            {
                const int hx = h / 3 - 1, hy = h % 3 - 1;
                vp->setCursor(hx == 0 ? Qt::SizeVerCursor : hy == 0 ? Qt::SizeHorCursor
                                                                    : (hx * hy > 0 ? Qt::SizeBDiagCursor : Qt::SizeFDiagCursor));
            }
        }
        else
        {
            const int toolbar = hitGizmoToolbar(vp, e->position());
            const int handle = toolbar < 0 ? hitGizmo(vp, e->position()) : -1;
            if (toolbar != m_toolbarHover || handle != m_handleHover || vp != m_hoverVp)
            {
                m_toolbarHover = toolbar;
                m_handleHover = handle;
                m_hoverVp = vp;
                vp->update();
            }
            if (toolbar >= 0)
                vp->setCursor(Qt::PointingHandCursor);
            else
                vp->unsetCursor();
        }
        return;
    }
    if (vp != m_vp)
        return;
    m_cur = e->pos();
    if (!m_moved && (m_cur - m_press).manhattanLength() < 3)
        return;
    m_moved = true;
    const Camera& cam = vp->camera();

    switch (m_mode)
    {
    case Mode::Move:
    {
        QVector3D cur;
        if (!vp->planePoint(e->position(), vp->isOrtho() ? cam.axisD() : 2, vp->isOrtho() ? 0.f : m_startPt.z(), cur))
            return;
        QVector3D delta = cur - m_startPt;
        delta[vp->isOrtho() ? cam.axisD() : 2] = 0.f;
        applyDelta(m_ctx->snap(delta));
        break;
    }
    case Mode::Gizmo:
    {
        if (m_gizmoMode == GizmoMode::Rotate)
        {
            if (m_rotationScreen)
            {
                const QPointF drag = e->position() - QPointF(m_press);
                m_rotationAccumulated = float(QPointF::dotProduct(drag, m_rotationTangent)) / m_rotationPixels;
            }
            else
            {
                QVector3D current;
                if (!rotationVector(vp, e->position(), m_gizmoCenter, m_dragNormal, current))
                    return;
                m_rotationAccumulated += std::atan2(
                    QVector3D::dotProduct(m_dragNormal, QVector3D::crossProduct(m_rotationStart, current)),
                    QVector3D::dotProduct(m_rotationStart, current));
                m_rotationStart = current;
            }
            applyRotation(m_dragNormal, m_rotationAccumulated);
        }
        else if (m_axis < 3)
        {
            float t;
            if (!axisParam(vp, e->position(), m_gizmoCenter, m_axis, t))
                return;
            const float delta = t - m_axisStart;
            if (m_gizmoMode == GizmoMode::Move)
                applyGizmoMove(kAxisDirs[m_axis] * m_ctx->snap(delta));
            else
                applyScale(axisScaleFactor(delta));
        }
        else if (m_axis == kUniformHandle && m_gizmoMode == GizmoMode::Scale)
        {
            const QPoint drag = m_cur - m_press;
            applyScale(axisScaleFactor(float(drag.x() - drag.y()) * cam.unitsPerPixel(m_gizmoCenter)));
        }
        else
        {
            QVector3D hit;
            if (!planeHit(vp, e->position(), m_gizmoCenter, m_dragNormal, hit))
                return;
            QVector3D delta = hit - m_planeStart;
            if (m_gizmoMode == GizmoMode::Move)
            {
                if (m_axis >= kPlaneHandle)
                    delta[m_axis - kPlaneHandle] = 0.f;
                applyGizmoMove(m_ctx->snap(delta));
            }
            else
            {
                const int normal = m_axis - kPlaneHandle;
                const QVector3D diagonal = (kAxisDirs[(normal + 1) % 3] + kAxisDirs[(normal + 2) % 3]).normalized();
                applyScale(axisScaleFactor(QVector3D::dotProduct(delta, diagonal)));
            }
        }
        break;
    }
    case Mode::Rotate2D:
    {
        const int d = cam.axisD();
        QVector3D cur;
        if (!vp->planePoint(e->position(), d, m_gizmoCenter[d], cur))
            return;
        QVector3D a = m_startPt - m_gizmoCenter, b = cur - m_gizmoCenter;
        a[d] = 0.f;
        b[d] = 0.f;
        if (a.lengthSquared() < 1e-6f || b.lengthSquared() < 1e-6f)
            return;
        const QVector3D axis = kAxisDirs[d];
        const float angle = std::atan2(QVector3D::dotProduct(axis, QVector3D::crossProduct(a, b)), QVector3D::dotProduct(a, b));
        applyRotation(axis, angle);
        break;
    }
    case Mode::Resize:
        applyResize(vp, e->position());
        break;
    case Mode::Marquee:
        vp->update();
        break;
    default:
        break;
    }
}

void SelectTool::mouseRelease(Viewport* vp, QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton || m_mode == Mode::None)
        return;
    MapDocument* doc = m_ctx->doc();
    const Mode mode = m_mode;
    m_mode = Mode::None; // not busy any more: the commit below may emit signals
    switch (mode)
    {
    case Mode::Move:
        if (m_moved)
            doc->commitFromPreview(m_before, tr("Move Objects"));
        else if (m_wasSelected && vp->isOrtho() && handleSelectionBounds().valid())
            m_rotateHandles = !m_rotateHandles;
        break;
    case Mode::Gizmo:
        if (m_moved)
            doc->commitFromPreview(m_before, m_gizmoMode == GizmoMode::Move ? tr("Move Objects") : m_gizmoMode == GizmoMode::Scale ? tr("Scale Objects")
                                                                                                                                   : tr("Rotate Objects"));
        break;
    case Mode::Rotate2D:
        if (m_moved)
            doc->commitFromPreview(m_before, tr("Rotate Objects"));
        break;
    case Mode::Resize:
        if (m_moved)
            doc->commitFromPreview(m_before, tr("Resize Objects"));
        break;
    case Mode::Marquee:
    {
        QSet<ObjectId> sel = m_toggle ? doc->selection() : QSet<ObjectId>();
        if (m_moved)
        {
            const QRectF r = QRectF(m_press, m_cur).normalized();
            for (const auto& kvp : doc->objects())
            {
                const MapObject& o = kvp.second;
                if (!doc->isVisible(o))
                    continue;
                const AABB b = o.worldBounds();
                bool inside = true;
                if (vp->isOrtho())
                {
                    for (int i = 0; i < 8 && inside; ++i)
                    {
                        QPointF s;
                        inside = vp->camera().project(b.corner(i), s) && r.contains(s);
                    }
                }
                else
                {
                    QPointF s;
                    inside = vp->camera().project(b.center(), s) && r.contains(s);
                }
                if (inside)
                    sel.insert(o.id);
            }
        }
        if (!sel.isEmpty() || !m_toggle)
            m_rotateHandles = false;
        doc->setSelection(sel);
        break;
    }
    default:
        break;
    }
    m_before.clear();
    vp->update();
}

void SelectTool::keyPress(Viewport* vp, QKeyEvent* e)
{
    MapDocument* doc = m_ctx->doc();
    if (e->key() == Qt::Key_Escape)
    {
        if (m_mode != Mode::None)
            cancelDrag();
        else
            doc->clearSelection();
        return;
    }
    if (m_mode == Mode::None && !vp->isLooking() && !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier)))
    {
        switch (e->key())
        {
        case Qt::Key_1:
            setGizmoMode(GizmoMode::Move);
            return;
        case Qt::Key_2:
            setGizmoMode(GizmoMode::Scale);
            return;
        case Qt::Key_3:
            setGizmoMode(GizmoMode::Rotate);
            return;
        default:
            break;
        }
    }
    if (doc->selection().isEmpty() || m_mode != Mode::None)
        return;

    const Camera& cam = vp->camera();
    const float g = float(std::max(1, m_ctx->gridSize()));
    QVector3D d;
    switch (e->key())
    {
    case Qt::Key_Left:
        d[vp->isOrtho() ? cam.axisH() : 0] = -g;
        break;
    case Qt::Key_Right:
        d[vp->isOrtho() ? cam.axisH() : 0] = g;
        break;
    case Qt::Key_Up:
        d[vp->isOrtho() ? cam.axisV() : 1] = g;
        break;
    case Qt::Key_Down:
        d[vp->isOrtho() ? cam.axisV() : 1] = -g;
        break;
    case Qt::Key_PageUp:
        d[2] = g;
        break;
    case Qt::Key_PageDown:
        d[2] = -g;
        break;
    default:
        return;
    }
    QVector<MapObject> after;
    for (ObjectId id : doc->selectionList())
        if (const MapObject* o = doc->find(id))
        {
            MapObject c = *o;
            c.origin += d;
            after.push_back(c);
        }
    doc->modify(after, tr("Nudge Objects"), "nudge");
}

void SelectTool::draw(Viewport* vp, Batch& b)
{
    if (vp->isOrtho())
    {
        const AABB sb = handleSelectionBounds();
        if (!sb.valid())
            return;
        for (int i = 0; i < 9; ++i)
        {
            if (i == 4)
                continue;
            QVector3D w;
            handleScreenPos(vp, i, sb, &w);
            if (m_rotateHandles)
            {
                if (i % 2 == 0)
                    circleMarker(b, vp, w, 5.f, QColor(255, 255, 255));
            }
            else
            {
                marker(b, vp, w, 3.5f, QColor(255, 255, 255));
            }
        }
    }
    else if (!m_ctx->doc()->selection().isEmpty())
    {
        drawGizmo(vp, b);
    }
}

void SelectTool::drawGizmo(Viewport* vp, Batch& b)
{
    const Camera& cam = vp->camera();
    const QVector3D c = gizmoDisplayCenter();
    const float L = gizmoLength(vp, c);
    const QVector3D view = viewDirection(cam, c);
    const bool dragging = m_mode == Mode::Gizmo;
    const int hot = dragging ? m_axis : (m_hoverVp == vp ? m_handleHover : -1);
    auto colorFor = [&](int handle, const QColor& base)
    { return handle == hot ? kHighlight : base; };

    if (m_gizmoMode == GizmoMode::Rotate)
    {
        // pass 0: far halves only, 1: near halves only, 2: whole ring
        auto ring = [&](int handle, float radius, const QColor& col, float width, int pass)
        {
            QVector3D u, v;
            ringBasis(cam, c, handle, u, v);
            QVector3D previous = c + u * radius;
            for (int segment = 1; segment <= kRingSegments; ++segment)
            {
                const float angle = 2.f * kPi * segment / kRingSegments;
                const QVector3D current = c + (u * std::cos(angle) + v * std::sin(angle)) * radius;
                const bool near = QVector3D::dotProduct((previous + current) * 0.5f - c, view) <= 0.f;
                if (pass == 2 || near == (pass == 1))
                    strip(b, cam, previous, current, width, pass == 0 ? withAlpha(col, 80) : col);
                previous = current;
            }
        };
        if (dragging)
        {
            // Only the grabbed ring, with the swept angle filled in.
            const float radius = L * (m_axis == kScreenRing ? kScreenRingScale : 1.f);
            const QVector3D side = QVector3D::crossProduct(m_dragNormal, m_rotationRef);
            const int steps = std::clamp(int(std::abs(m_rotationApplied) / (2.f * kPi) * kRingSegments) + 1, 1, kRingSegments * 4);
            QVector3D previous = c + m_rotationRef * radius;
            for (int i = 1; i <= steps; ++i)
            {
                const float angle = m_rotationApplied * i / steps;
                const QVector3D current = c + (m_rotationRef * std::cos(angle) + side * std::sin(angle)) * radius;
                b.tri(c, previous, current, QColor(255, 235, 90, 55), true);
                previous = current;
            }
            ring(m_axis, radius, kHighlight, 3.f, 2);
            strip(b, cam, c, c + m_rotationRef * radius, 1.5f, QColor(235, 238, 245, 170));
            strip(b, cam, c, previous, 2.f, kHighlight);
            disc(b, cam, c, cam.unitsPerPixel(c) * 3.f, kHighlight);
            return;
        }
        ring(kScreenRing, L * kScreenRingScale, colorFor(kScreenRing, QColor(220, 224, 232, 190)), 2.f, 2);
        for (int pass = 0; pass < 2; ++pass)
            for (int axis = 0; axis < 3; ++axis)
                ring(axis, L, colorFor(axis, kAxisColors[axis]), 3.f, pass);
        disc(b, cam, c, cam.unitsPerPixel(c) * 3.f, QColor(235, 238, 245, 200));
        return;
    }

    const bool scale = m_gizmoMode == GizmoMode::Scale;
    if (dragging && m_axis < 3 && !scale)
        b.line(m_gizmoCenter - kAxisDirs[m_axis] * (L * 60.f), m_gizmoCenter + kAxisDirs[m_axis] * (L * 60.f),
            withAlpha(kAxisColors[m_axis], 110), true);

    // two-axis handles
    for (int axis = 0; axis < 3; ++axis)
    {
        if (!planeUsable(view, axis))
            continue;
        const int handle = kPlaneHandle + axis;
        QVector3D u, v;
        gizmoPlaneBasis(axis, u, v);
        const QColor uColor = colorFor(handle, kAxisColors[(axis + 1) % 3]);
        const QColor vColor = colorFor(handle, kAxisColors[(axis + 2) % 3]);
        const QColor fill = handle == hot ? QColor(255, 235, 90, 140) : QColor(235, 238, 245, 50);
        if (scale)
        {
            const QVector3D ui = c + u * (kScalePlaneLo * L), uo = c + u * (kScalePlaneHi * L);
            const QVector3D vi = c + v * (kScalePlaneLo * L), vo = c + v * (kScalePlaneHi * L);
            b.quad(ui, uo, vo, vi, fill, true, 1.f);
            const QVector3D mid = (uo + vo) * 0.5f;
            strip(b, cam, uo, mid, 2.f, uColor);
            strip(b, cam, mid, vo, 2.f, vColor);
        }
        else
        {
            const QVector3D p00 = c + (u * kPlaneLo + v * kPlaneLo) * L, p10 = c + (u * kPlaneHi + v * kPlaneLo) * L;
            const QVector3D p11 = c + (u * kPlaneHi + v * kPlaneHi) * L, p01 = c + (u * kPlaneLo + v * kPlaneHi) * L;
            b.quad(p00, p10, p11, p01, fill, true, 1.f);
            strip(b, cam, p01, p11, 2.f, uColor);
            strip(b, cam, p10, p11, 2.f, vColor);
        }
    }

    // axes, farthest first
    int order[3] = { 0, 1, 2 };
    std::sort(order, order + 3, [&](int a, int z)
        { return QVector3D::dotProduct(kAxisDirs[a], view) > QVector3D::dotProduct(kAxisDirs[z], view); });
    GizmoMesh mesh{ cam, {} };
    for (int axis : order)
    {
        if (!axisUsable(view, axis))
            continue;
        const QColor col = colorFor(axis, kAxisColors[axis]);
        const QVector3D dir = kAxisDirs[axis];
        const QVector3D tip = c + dir * L;
        const QVector3D start = c + dir * (L * 0.1f);
        if (scale)
        {
            const float half = L * 0.06f;
            strip(b, cam, start, tip - dir * half, 3.f, col);
            mesh.cube(tip, half, col);
        }
        else
        {
            const QVector3D base = tip - dir * (L * 0.24f);
            strip(b, cam, start, base, 3.f, col);
            mesh.cone(base, tip, L * 0.075f, col);
        }
        mesh.flush(b);
    }

    // centre
    const float px = cam.unitsPerPixel(c);
    if (scale)
    {
        mesh.cube(c, L * 0.075f, colorFor(kUniformHandle, QColor(225, 228, 235)));
        mesh.flush(b);
    }
    else
    {
        disc(b, cam, c, px * 7.5f, QColor(17, 20, 27, 200));
        disc(b, cam, c, px * 6.f, colorFor(kUniformHandle, QColor(225, 228, 235)));
    }
}

void SelectTool::paintOverlay(Viewport* vp, QPainter& p)
{
    if (!vp->isOrtho())
    {
        const QRectF first = gizmoToolbarButtonRect(vp, 0);
        const QRectF last = gizmoToolbarButtonRect(vp, 2);
        const QRectF toolbar = QRectF(first.left() - 4.0, first.top() - 4.0,
            last.right() - first.left() + 8.0,
            first.height() + 8.0);
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor(58, 65, 80, 220), 1.0));
        p.setBrush(QColor(17, 20, 27, 228));
        p.drawRoundedRect(toolbar, 6.0, 6.0);

        const QString icons[] = { QStringLiteral("move"), QStringLiteral("scale"), QStringLiteral("rotate") };
        for (int i = 0; i < 3; ++i)
        {
            const bool active = int(m_gizmoMode) == i;
            const bool hovered = m_toolbarHover == i;
            const QRectF button = gizmoToolbarButtonRect(vp, i);
            p.setPen(active ? QPen(QColor(245, 181, 74), 1.0)
                            : QPen(QColor(58, 65, 80, hovered ? 230 : 150), 1.0));
            p.setBrush(active ? QColor(70, 54, 24, 235)
                    : hovered ? QColor(29, 34, 44, 235)
                              : QColor(22, 26, 34, 215));
            p.drawRoundedRect(button, 3.0, 3.0);
            constexpr qreal iconSize = 18.0;
            kes::style::paintIcon(p, QRectF(button.center() - QPointF(iconSize, iconSize) / 2, QSizeF(iconSize, iconSize)),
                icons[i], active ? QColor(255, 226, 170) : QColor(223, 226, 232));
            static const char* const keys[] = { "1", "2", "3" };
            QFont font = p.font();
            font.setPointSizeF(6.5);
            font.setBold(true);
            p.setFont(font);
            p.setPen(active ? QColor(255, 226, 170, 200) : QColor(150, 156, 168, 200));
            p.drawText(button.adjusted(0, 0, -2, 0), Qt::AlignRight | Qt::AlignBottom, QLatin1String(keys[i]));
        }
        p.restore();
    }
    if (vp == m_vp && m_moved && (m_mode == Mode::Resize || m_mode == Mode::Rotate2D || m_mode == Mode::Move))
    {
        const AABB handles = handleSelectionBounds();
        const AABB b = handles.valid() ? handles : m_ctx->doc()->selectionBounds();
        if (b.valid())
        {
            const QVector3D s = b.size();
            const QString text = m_mode == Mode::Rotate2D
                ? tr("Rotating")
                : QString("%1 x %2 x %3").arg(s.x(), 0, 'g', 5).arg(s.y(), 0, 'g', 5).arg(s.z(), 0, 'g', 5);
            drawLabel(p, QPointF(m_cur) + QPointF(14, 14), text);
        }
    }
    if (vp == m_vp && m_moved && m_mode == Mode::Gizmo)
    {
        QString text;
        if (m_gizmoMode == GizmoMode::Scale)
            text = QString("x%1").arg(double(m_scaleFactor), 0, 'f', 2);
        else if (m_gizmoMode == GizmoMode::Rotate)
            text = QString("%1").arg(double(m_rotationApplied * 180.f / kPi), 0, 'f', 1) + QChar(0x00B0);
        else if (m_axis < 3)
            text = QString("%1  %2").arg(QChar("XYZ"[m_axis])).arg(double(m_gizmoOffset[m_axis]), 0, 'g', 6);
        else
            text = QString("%1, %2, %3").arg(double(m_gizmoOffset.x()), 0, 'g', 6).arg(double(m_gizmoOffset.y()), 0, 'g', 6).arg(double(m_gizmoOffset.z()), 0, 'g', 6);
        drawLabel(p, QPointF(m_cur) + QPointF(14, 14), text);
    }
    if (m_mode == Mode::Marquee && m_moved && vp == m_vp)
    {
        p.setPen(QPen(kOrange, 1, Qt::DashLine));
        p.setBrush(QColor(kOrange.red(), kOrange.green(), kOrange.blue(), 30));
        p.drawRect(QRect(m_press, m_cur).normalized());
    }
}

AABB BlockTool::ghost() const
{
    AABB b;
    b.mn[m_h] = std::min(m_a[m_h], m_b[m_h]);
    b.mx[m_h] = std::max(m_a[m_h], m_b[m_h]);
    b.mn[m_v] = std::min(m_a[m_v], m_b[m_v]);
    b.mx[m_v] = std::max(m_a[m_v], m_b[m_v]);
    b.mn[m_d] = m_depthMin;
    b.mx[m_d] = m_depthMax;
    return b;
}

void BlockTool::mousePress(Viewport* vp, QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const Camera& cam = vp->camera();
    QVector3D w;
    if (vp->isOrtho())
    {
        m_h = cam.axisH();
        m_v = cam.axisV();
        m_d = cam.axisD();
        // Like Hammer: reuse the selection's extent along the depth axis when there is one.
        const AABB sel = m_ctx->doc()->selectionBounds();
        if (sel.valid() && sel.size()[m_d] >= 1.f)
        {
            m_depthMin = sel.mn[m_d];
            m_depthMax = sel.mx[m_d];
        }
        else
        {
            m_depthMin = 0.f;
            m_depthMax = float(m_height);
        }
        if (!vp->planePoint(e->position(), m_d, m_depthMin, w))
            return;
    }
    else
    {
        if (!vp->pickPoint(e->position(), w))
            return;
        m_h = 0;
        m_v = 1;
        m_d = 2;
        m_depthMin = m_ctx->snap(w.z());
        m_depthMax = m_depthMin + float(m_height);
    }
    m_a = m_b = m_ctx->snap(w);
    m_vp = vp;
    m_active = true;
    vp->update();
}

void BlockTool::mouseMove(Viewport* vp, QMouseEvent* e)
{
    if (!m_active || vp != m_vp)
        return;
    QVector3D w;
    if (vp->planePoint(e->position(), m_d, m_depthMin, w))
    {
        m_b = m_ctx->snap(w);
        for (Viewport* v : m_ctx->viewports())
            v->update();
    }
}

void BlockTool::mouseRelease(Viewport* vp, QMouseEvent* e)
{
    if (!m_active || e->button() != Qt::LeftButton)
        return;
    m_active = false;
    const AABB g = ghost();
    if (g.size()[m_h] < 1.f || g.size()[m_v] < 1.f)
    {
        for (Viewport* v : m_ctx->viewports())
            v->update();
        return;
    }
    Primitives::Params params = m_params;
    params.material = m_ctx->currentMaterial();
    const QVector<Brush> brushes = Primitives::build(g, params);
    if (brushes.isEmpty())
    {
        m_ctx->log(tr("Block tool: that %1 is too small to build.").arg(Primitives::name(m_params.kind).toLower()), LogLevel::Warning);
        vp->update();
        return;
    }
    QVector<MapObject> objs;
    for (const Brush& b : brushes)
    {
        MapObject o;
        o.solid = true;
        o.setWorldBrushes({ b });
        objs.push_back(o);
    }
    m_ctx->doc()->addObjects(objs, tr("Create %1").arg(Primitives::name(m_params.kind)));
}

void BlockTool::keyPress(Viewport* vp, QKeyEvent* e)
{
    if (e->key() == Qt::Key_Escape && m_active)
    {
        m_active = false;
        vp->update();
    }
}

void BlockTool::draw(Viewport*, Batch& b)
{
    if (!m_active)
        return;
    const AABB g = ghost();
    if (g.size()[m_h] < 1.f || g.size()[m_v] < 1.f)
        return;
    const QVector<Brush> brushes = Primitives::build(g, m_params);
    if (brushes.isEmpty())
    {
        b.wireBox(g, kOrange, true);
        return;
    }
    b.wireBox(g, QColor(kOrange.red(), kOrange.green(), kOrange.blue(), 70), true);
    for (const Brush& br : brushes)
    {
        b.brushFaces(br, QColor(kOrange.red(), kOrange.green(), kOrange.blue(), 45), true);
        b.brushEdges(br, kOrange, true);
    }
}

void BlockTool::paintOverlay(Viewport* vp, QPainter& p)
{
    if (!m_active || vp != m_vp)
        return;
    const AABB g = ghost();
    const QVector3D s = g.size();
    QPointF at;
    if (!vp->camera().project(QVector3D(g.mx.x(), g.mx.y(), g.mx.z()), at))
        return;
    drawLabel(p, at + QPointF(10, 6), QString("%1  %2 x %3 x %4").arg(Primitives::name(m_params.kind)).arg(s.x()).arg(s.y()).arg(s.z()));
}

QWidget* BlockTool::createOptionsPanel(QWidget* parent)
{
    auto* w = new QWidget(parent);
    auto* f = new QFormLayout(w);
    f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    auto* shape = new QComboBox(w);
    for (Primitives::Kind k : { Primitives::Kind::Block, Primitives::Kind::Wedge, Primitives::Kind::Cylinder,
             Primitives::Kind::Spike, Primitives::Kind::Sphere, Primitives::Kind::Arch, Primitives::Kind::Stairs })
        shape->addItem(Primitives::name(k), int(k));
    f->addRow(tr("Primitive"), shape);

    auto* sides = new QSpinBox(w);
    sides->setRange(3, 64);
    sides->setValue(m_params.sides);
    f->addRow(tr("Sides"), sides);

    auto* arc = new QDoubleSpinBox(w);
    arc->setRange(1, 360);
    arc->setValue(m_params.archDegrees);
    arc->setSuffix(QStringLiteral("°"));
    f->addRow(tr("Arc"), arc);

    auto* start = new QDoubleSpinBox(w);
    start->setRange(-360, 360);
    start->setValue(m_params.archStart);
    start->setSuffix(QStringLiteral("°"));
    f->addRow(tr("Start angle"), start);

    auto* wall = new QDoubleSpinBox(w);
    wall->setRange(1, 4096);
    wall->setValue(m_params.wallWidth);
    f->addRow(tr("Wall width"), wall);

    auto* steps = new QSpinBox(w);
    steps->setRange(1, 256);
    steps->setValue(m_params.steps);
    f->addRow(tr("Steps"), steps);

    auto* dir = new QComboBox(w);
    dir->addItems({ tr("Rising to +Y (north)"), tr("Rising to +X (east)"), tr("Rising to -Y (south)"), tr("Rising to -X (west)") });
    f->addRow(tr("Direction"), dir);

    auto* depth = new QSpinBox(w);
    depth->setRange(1, 65536);
    depth->setValue(m_height);
    depth->setToolTip(tr("Height used when nothing is selected, and for blocks drawn in the 3D view."));
    f->addRow(tr("Default depth"), depth);

    auto refreshRows = [=]
    {
        const auto k = Primitives::Kind(shape->currentData().toInt());
        const bool round = k == Primitives::Kind::Cylinder || k == Primitives::Kind::Spike ||
            k == Primitives::Kind::Sphere || k == Primitives::Kind::Arch;
        f->setRowVisible(sides, round);
        f->setRowVisible(arc, k == Primitives::Kind::Arch);
        f->setRowVisible(start, k == Primitives::Kind::Arch);
        f->setRowVisible(wall, k == Primitives::Kind::Arch);
        f->setRowVisible(steps, k == Primitives::Kind::Stairs);
        f->setRowVisible(dir, k == Primitives::Kind::Stairs || k == Primitives::Kind::Wedge);
    };
    refreshRows();

    connect(shape, qOverload<int>(&QComboBox::currentIndexChanged), this, [=, this]
        {
        m_params.kind = Primitives::Kind(shape->currentData().toInt());
        refreshRows(); });
    connect(sides, qOverload<int>(&QSpinBox::valueChanged), this, [this](int v)
        { m_params.sides = v; });
    connect(arc, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double v)
        { m_params.archDegrees = float(v); });
    connect(start, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double v)
        { m_params.archStart = float(v); });
    connect(wall, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double v)
        { m_params.wallWidth = float(v); });
    connect(steps, qOverload<int>(&QSpinBox::valueChanged), this, [this](int v)
        { m_params.steps = v; });
    connect(dir, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int v)
        { m_params.direction = v; });
    connect(depth, qOverload<int>(&QSpinBox::valueChanged), this, [this](int v)
        { m_height = v; });
    return w;
}

namespace
{
    // Solid classes are placed as a box resting on the clicked point, resized afterwards like any brush.
    constexpr float kSolidEntityBox = 64.f;

    AABB entityPreviewBox(const ClassDef& def, const QVector3D& pt)
    {
        if (def.kind == ClassKind::Solid)
        {
            const float h = kSolidEntityBox * 0.5f;
            return AABB(pt + QVector3D(-h, -h, 0.f), pt + QVector3D(h, h, kSolidEntityBox));
        }
        return AABB(pt + (def.hasSize ? def.mins : QVector3D(-8, -8, -8)), pt + (def.hasSize ? def.maxs : QVector3D(8, 8, 8)));
    }
}

void EntityTool::mousePress(Viewport* vp, QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const ClassDef* def = m_ctx->registry()->resolved(m_ctx->entityClass());
    if (!def || def->kind == ClassKind::Base)
    {
        m_ctx->log(tr("Entity tool: pick an entity class in Tool Options first."), LogLevel::Warning);
        return;
    }
    QVector3D pt;
    if (!vp->pickPoint(e->position(), pt))
        return;
    MapObject o;
    o.origin = m_ctx->snap(pt);
    if (def->kind == ClassKind::Solid)
    {
        o.solid = true;
        applyClassDefaults(o, *def);
        o.setWorldBrushes({ Brush::box(entityPreviewBox(*def, o.origin), m_ctx->currentMaterial()) });
    }
    else
    {
        applyClassDefaults(o, *def);
    }
    o.name = m_ctx->doc()->uniqueName(def->name);
    m_ctx->doc()->addObject(o, tr("Create Entity"));
}

void EntityTool::mouseMove(Viewport* vp, QMouseEvent* e)
{
    QVector3D pt;
    m_hover = vp->pickPoint(e->position(), pt);
    if (m_hover)
        m_hoverPt = m_ctx->snap(pt);
    for (Viewport* v : m_ctx->viewports())
        v->update();
}

void EntityTool::draw(Viewport*, Batch& b)
{
    if (!m_hover)
        return;
    const ClassDef* def = m_ctx->registry()->resolved(m_ctx->entityClass());
    if (!def || def->kind == ClassKind::Base)
        return;
    const AABB bb = entityPreviewBox(*def, m_hoverPt);
    QColor c = def->hasColor ? def->color : QColor(80, 160, 255);
    b.wireBox(bb, c.lighter(130), true);
    c.setAlpha(70);
    b.solidBox(bb, c, true);
}

QWidget* EntityTool::createOptionsPanel(QWidget* parent)
{
    auto* w = new QWidget(parent);
    auto* lay = new QVBoxLayout(w);
    lay->setContentsMargins(6, 6, 6, 6);
    auto* filter = new QLineEdit(w);
    filter->setPlaceholderText(tr("Filter entity classes..."));
    filter->setClearButtonEnabled(true);
    auto* tree = new QTreeWidget(w);
    tree->setHeaderHidden(true);
    tree->setRootIsDecorated(true);
    auto* desc = new QLabel(w);
    desc->setWordWrap(true);
    desc->setMinimumHeight(48);
    lay->addWidget(new QLabel(tr("Entity class"), w));
    lay->addWidget(filter);
    lay->addWidget(tree, 1);
    desc->hide();

    constexpr int kClassRole = Qt::UserRole + 1;
    EditorContext* ctx = m_ctx;
    auto collapsedGroups = std::make_shared<QSet<QString>>();
    auto findClassItem = [=](const QString& name) -> QTreeWidgetItem*
    {
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
            if ((*it)->data(0, kClassRole).toString().compare(name, Qt::CaseInsensitive) == 0)
                return *it;
        return nullptr;
    };
    auto populate = [=]
    {
        QSignalBlocker block(tree);
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
        {
            const QString path = (*it)->data(0, Qt::UserRole).toString();
            if (!path.isEmpty() && (*it)->childCount())
            {
                if ((*it)->isExpanded())
                    collapsedGroups->remove(path);
                else
                    collapsedGroups->insert(path);
            }
        }
        tree->clear();
        const QString f = filter->text().trimmed();

        QVector<const ClassDef*> defs = ctx->registry()->classes(ClassKind::Point);
        defs += ctx->registry()->classes(ClassKind::Solid);
        QVector<QPair<QString, const ClassDef*>> rows;
        for (const ClassDef* c : defs)
        {
            if (!f.isEmpty() && !c->name.contains(f, Qt::CaseInsensitive))
                continue;
            const ClassDef* r = ctx->registry()->resolved(c->name);
            rows.push_back({ r ? r->group : QString(), c });
        }
        // Groups first (alphabetically), ungrouped classes last.
        std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b)
            {
            if (a.first.isEmpty() != b.first.isEmpty()) return b.first.isEmpty();
            const int g = a.first.compare(b.first, Qt::CaseInsensitive);
            if (g != 0) return g < 0;
            return a.second->name.compare(b.second->name, Qt::CaseInsensitive) < 0; });

        QHash<QString, QTreeWidgetItem*> groups;
        std::function<QTreeWidgetItem*(const QString&)> groupItem = [&](const QString& path) -> QTreeWidgetItem*
        {
            if (path.isEmpty())
                return nullptr;
            if (auto it = groups.find(path); it != groups.end())
                return *it;
            const int slash = path.lastIndexOf('/');
            QTreeWidgetItem* parent = slash > 0 ? groupItem(path.left(slash)) : nullptr;
            auto* g = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree);
            g->setText(0, path.mid(slash + 1));
            g->setData(0, Qt::UserRole, path);
            g->setFlags(Qt::ItemIsEnabled);
            QFont font = g->font(0);
            font.setBold(true);
            g->setFont(0, font);
            groups.insert(path, g);
            return g;
        };

        for (const auto& [group, c] : rows)
        {
            QString path;
            for (const QString& part : group.split('/', Qt::SkipEmptyParts))
                path += (path.isEmpty() ? "" : "/") + part.trimmed();
            QTreeWidgetItem* parent = groupItem(path);
            auto* it = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree);
            const ClassDef* r = ctx->registry()->resolved(c->name);
            const QColor colour = r && r->hasColor ? r->color : QColor(80, 160, 255);
            QPixmap pm(12, 12);
            if (c->kind == ClassKind::Solid)
            {
                // outlined swatch = brush entity
                pm.fill(Qt::transparent);
                QPainter p(&pm);
                p.setPen(QPen(colour, 2));
                p.drawRect(1, 1, 10, 10);
            }
            else
            {
                pm.fill(colour);
            }
            it->setIcon(0, QIcon(pm));
            it->setText(0, c->name);
            it->setData(0, kClassRole, c->name);
            if (r && !r->description.isEmpty())
                it->setToolTip(0, r->description);
        }
        for (auto it = groups.begin(); it != groups.end(); ++it)
            it.value()->setExpanded(!f.isEmpty() || !collapsedGroups->contains(it.key()));
        if (QTreeWidgetItem* cur = findClassItem(ctx->entityClass()))
            tree->setCurrentItem(cur);
    };
    populate();
    connect(filter, &QLineEdit::textChanged, w, populate);
    connect(ctx->registry(), &EntityRegistry::changed, w, populate);
    connect(tree, &QTreeWidget::currentItemChanged, w, [=](QTreeWidgetItem* item)
        {
        const QString name = item ? item->data(0, kClassRole).toString() : QString();
        if (name.isEmpty()) return;
        ctx->setEntityClass(name);
        const ClassDef* r = ctx->registry()->resolved(name);
        desc->setText(r ? r->description : QString()); });
    connect(ctx, &EditorContext::entityClassChanged, w, [=]
        {
        if (QTreeWidgetItem *it = findClassItem(ctx->entityClass())) tree->setCurrentItem(it); });
    if (ctx->entityClass().isEmpty())
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
            if (!(*it)->data(0, kClassRole).toString().isEmpty())
            {
                tree->setCurrentItem(*it);
                break;
            }
    return w;
}

bool ClipTool::plane(Plane& out) const
{
    if (!m_hasLine)
        return false;
    const QVector3D dir = m_p[1] - m_p[0];
    QVector3D n = QVector3D::crossProduct(dir, kAxisDirs[m_axis]);
    if (n.lengthSquared() < 1e-6f)
        return false;
    n.normalize();
    out = { n, QVector3D::dotProduct(n, m_p[0]) };
    return true;
}

void ClipTool::mousePress(Viewport* vp, QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    if (!vp->isOrtho())
    {
        m_ctx->log(tr("Clip tool: draw the clipping line in a Top/Front/Side view."), LogLevel::Warning);
        return;
    }
    const Camera& cam = vp->camera();
    if (m_hasLine && m_axis == cam.axisD())
    {
        for (int i = 0; i < 2; ++i)
        {
            QPointF s;
            if (cam.project(m_p[i], s) && QLineF(s, e->position()).length() < 8.0)
            {
                m_drag = i;
                m_vp = vp;
                return;
            }
        }
    }
    QVector3D w;
    if (!vp->planePoint(e->position(), cam.axisD(), 0.f, w))
        return;
    m_axis = cam.axisD();
    m_p[0] = m_p[1] = m_ctx->snap(w);
    m_p[0][m_axis] = m_p[1][m_axis] = 0.f;
    m_hasLine = true;
    m_drag = 1;
    m_vp = vp;
}

void ClipTool::mouseMove(Viewport* vp, QMouseEvent* e)
{
    if (m_drag < 0 || vp != m_vp)
        return;
    QVector3D w;
    if (!vp->planePoint(e->position(), m_axis, 0.f, w))
        return;
    w = m_ctx->snap(w);
    w[m_axis] = 0.f;
    m_p[m_drag] = w;
    for (Viewport* v : m_ctx->viewports())
        v->update();
}

void ClipTool::mouseRelease(Viewport*, QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton || m_drag < 0)
        return;
    m_drag = -1;
    if ((m_p[1] - m_p[0]).length() < 0.5f)
        m_hasLine = false;
    for (Viewport* v : m_ctx->viewports())
        v->update();
}

void ClipTool::cycleKeep()
{
    m_keep = m_keep == MapOps::ClipKeep::Both ? MapOps::ClipKeep::Front
        : m_keep == MapOps::ClipKeep::Front   ? MapOps::ClipKeep::Back
                                              : MapOps::ClipKeep::Both;
    emit keepChanged();
    for (Viewport* v : m_ctx->viewports())
        v->update();
}

void ClipTool::apply()
{
    Plane p;
    if (!plane(p))
    {
        m_ctx->log(tr("Clip tool: drag a clipping line first."), LogLevel::Warning);
        return;
    }
    MapOps::clip(m_ctx, p, m_keep);
    m_hasLine = false;
    for (Viewport* v : m_ctx->viewports())
        v->update();
}

void ClipTool::keyPress(Viewport* vp, QKeyEvent* e)
{
    switch (e->key())
    {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        apply();
        break;
    case Qt::Key_Tab:
        cycleKeep();
        break;
    case Qt::Key_Escape:
        m_hasLine = false;
        m_drag = -1;
        vp->update();
        break;
    default:
        break;
    }
}

void ClipTool::draw(Viewport* vp, Batch& b)
{
    if (!m_hasLine)
        return;
    Plane p;
    const bool havePlane = plane(p);
    if (havePlane)
    {
        const QColor kept(255, 200, 80), cut(220, 70, 60, 150);
        for (ObjectId id : m_ctx->doc()->selection())
        {
            const MapObject* o = m_ctx->doc()->find(id);
            if (!o || !o->solid)
                continue;
            for (const Brush& br : o->worldBrushes())
            {
                Brush front, back;
                br.split(p, &front, &back);
                if (!front.isValid() || !back.isValid())
                    continue;
                b.brushEdges(front, m_keep == MapOps::ClipKeep::Back ? cut : kept, true);
                b.brushEdges(back, m_keep == MapOps::ClipKeep::Front ? cut : kept, true);
                if (!vp->isOrtho())
                {
                    if (m_keep != MapOps::ClipKeep::Back)
                        b.brushFaces(front, QColor(255, 200, 80, 40), true);
                    if (m_keep != MapOps::ClipKeep::Front)
                        b.brushFaces(back, QColor(255, 200, 80, 40), true);
                }
            }
        }
    }
    if (vp->isOrtho() && vp->camera().axisD() == m_axis)
    {
        b.line(m_p[0], m_p[1], QColor(255, 255, 255), true);
        marker(b, vp, m_p[0], 3.5f, QColor(255, 255, 255));
        marker(b, vp, m_p[1], 3.5f, QColor(255, 255, 255));
    }
}

void ClipTool::paintOverlay(Viewport* vp, QPainter& p)
{
    if (!m_hasLine || !vp->isOrtho())
        return;
    const QString keep = m_keep == MapOps::ClipKeep::Both ? tr("both sides")
        : m_keep == MapOps::ClipKeep::Front               ? tr("front side")
                                                          : tr("back side");
    drawLabel(p, QPointF(6, 32), tr("Clip: keep %1  ·  Tab cycles  ·  Enter applies").arg(keep));
}

QWidget* ClipTool::createOptionsPanel(QWidget* parent)
{
    auto* w = new QWidget(parent);
    auto* lay = new QVBoxLayout(w);
    auto* group = new QButtonGroup(w);
    const QString labels[] = { tr("Keep both sides"), tr("Keep front side"), tr("Keep back side") };
    for (int i = 0; i < 3; ++i)
    {
        auto* r = new QRadioButton(labels[i], w);
        group->addButton(r, i);
        lay->addWidget(r);
    }
    group->button(int(m_keep))->setChecked(true);
    auto* applyButton = new QPushButton(tr("Clip (Enter)"), w);
    lay->addWidget(applyButton);
    lay->addStretch();
    connect(group, &QButtonGroup::idClicked, this, [this](int id)
        {
        m_keep = MapOps::ClipKeep(id);
        for (Viewport *v : m_ctx->viewports()) v->update(); });
    connect(this, &ClipTool::keepChanged, w, [this, group]
        { group->button(int(m_keep))->setChecked(true); });
    connect(applyButton, &QPushButton::clicked, this, &ClipTool::apply);
    return w;
}

void VertexTool::deactivate()
{
    cancel();
    m_selected.clear();
}

void VertexTool::cancel()
{
    if (m_dragging && m_moved && !m_before.isEmpty())
        m_ctx->doc()->previewReplace(m_before);
    m_dragging = m_moved = false;
    m_before.clear();
    for (Viewport* v : m_ctx->viewports())
        v->update();
}

QVector<VertexTool::VertexRef> VertexTool::verticesAt(Viewport* vp, const QPointF& p) const
{
    QVector<VertexRef> out;
    const MapDocument* doc = m_ctx->doc();
    for (ObjectId id : doc->selectionList())
    {
        const MapObject* o = doc->find(id);
        if (!o || !o->solid || !doc->isVisible(*o))
            continue;
        const QVector<Brush> world = o->worldBrushes();
        for (int bi = 0; bi < world.size(); ++bi)
            for (const QVector3D& v : world[bi].vertices())
            {
                QPointF s;
                if (vp->camera().project(v, s) && QLineF(s, p).length() < 7.0)
                    out.push_back({ id, bi, v });
            }
    }
    return out;
}

void VertexTool::mousePress(Viewport* vp, QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const QVector<VertexRef> hits = verticesAt(vp, e->position());
    const bool add = e->modifiers() & Qt::ControlModifier;
    if (hits.isEmpty())
    {
        if (!add)
            m_selected.clear();
        // Clicking an unselected solid selects it, so the tool is usable without switching back.
        if (const ObjectId id = vp->pickObject(e->position()))
        {
            const MapObject* o = m_ctx->doc()->find(id);
            if (o && o->solid && !m_ctx->doc()->selection().contains(id))
            {
                QSet<ObjectId> s = add ? m_ctx->doc()->selection() : QSet<ObjectId>();
                s.insert(id);
                m_ctx->doc()->setSelection(s);
            }
        }
        for (Viewport* v : m_ctx->viewports())
            v->update();
        return;
    }
    auto contains = [this](const VertexRef& r)
    {
        for (const VertexRef& s : m_selected)
            if (s.id == r.id && s.brush == r.brush && (s.world - r.world).lengthSquared() < 1e-4f)
                return true;
        return false;
    };
    const bool allSelected = std::all_of(hits.begin(), hits.end(), contains);
    if (!add && !allSelected)
        m_selected = hits;
    else if (add)
        for (const VertexRef& h : hits)
            if (!contains(h))
                m_selected.push_back(h);

    m_before.clear();
    for (ObjectId id : m_ctx->doc()->selectionList())
        if (const MapObject* o = m_ctx->doc()->find(id); o && o->solid)
            m_before.push_back(*o);
    const Camera& cam = vp->camera();
    m_planeAxis = vp->isOrtho() ? cam.axisD() : 2;
    const float planeValue = vp->isOrtho() ? 0.f : hits.first().world.z();
    if (!vp->planePoint(e->position(), m_planeAxis, planeValue, m_startPt))
        return;
    m_dragging = true;
    m_moved = false;
    m_vp = vp;
    m_press = e->pos();
    for (Viewport* v : m_ctx->viewports())
        v->update();
}

void VertexTool::applyOffset(const QVector3D& offset)
{
    QVector<MapObject> after = m_before;
    for (MapObject& o : after)
    {
        QVector<Brush> world = o.worldBrushes();
        bool changed = false;
        for (int bi = 0; bi < world.size(); ++bi)
        {
            QVector<QVector3D> pts = world[bi].vertices();
            bool moved = false;
            for (QVector3D& p : pts)
                for (const VertexRef& r : m_selected)
                    if (r.id == o.id && r.brush == bi && (r.world - p).lengthSquared() < 1e-4f)
                    {
                        p += offset;
                        moved = true;
                        break;
                    }
            if (!moved)
                continue;
            const Brush hull = Brush::convexHull(pts, world[bi].faces.first().material);
            if (hull.isValid())
            {
                world[bi] = hull;
                changed = true;
            }
        }
        if (changed)
            o.setWorldBrushes(world);
    }
    m_ctx->doc()->previewReplace(after);
}

void VertexTool::mouseMove(Viewport* vp, QMouseEvent* e)
{
    if (!m_dragging || vp != m_vp || m_selected.isEmpty())
        return;
    if (!m_moved && (e->pos() - m_press).manhattanLength() < 3)
        return;
    const float planeValue = vp->isOrtho() ? 0.f : m_selected.first().world.z();
    QVector3D cur;
    if (!vp->planePoint(e->position(), m_planeAxis, planeValue, cur))
        return;
    QVector3D offset = cur - m_startPt;
    offset[m_planeAxis] = 0.f;
    // Snap the grabbed vertex itself, not the offset, so off-grid vertices land on the grid.
    const QVector3D anchor = m_selected.first().world;
    QVector3D target = anchor + offset;
    for (int i = 0; i < 3; ++i)
        if (i != m_planeAxis)
            target[i] = m_ctx->snap(target[i]);
    offset = target - anchor;
    m_moved = true;
    applyOffset(offset);
    m_lastOffset = offset;
}

void VertexTool::mouseRelease(Viewport*, QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton || !m_dragging)
        return;
    m_dragging = false;
    if (m_moved)
    {
        m_ctx->doc()->commitFromPreview(m_before, tr("Move Vertices"));
        for (VertexRef& r : m_selected)
            r.world += m_lastOffset;
    }
    m_moved = false;
    m_before.clear();
    for (Viewport* v : m_ctx->viewports())
        v->update();
}

void VertexTool::keyPress(Viewport* vp, QKeyEvent* e)
{
    if (e->key() != Qt::Key_Escape)
        return;
    if (m_dragging)
        cancel();
    else
        m_selected.clear();
    vp->update();
}

void VertexTool::draw(Viewport* vp, Batch& b)
{
    const MapDocument* doc = m_ctx->doc();
    for (ObjectId id : doc->selectionList())
    {
        const MapObject* o = doc->find(id);
        if (!o || !o->solid || !doc->isVisible(*o))
            continue;
        const QVector<Brush> world = o->worldBrushes();
        for (int bi = 0; bi < world.size(); ++bi)
            for (const QVector3D& v : world[bi].vertices())
            {
                bool selected = false;
                for (const VertexRef& r : m_selected)
                {
                    const QVector3D cur = m_dragging && m_moved ? r.world + m_lastOffset : r.world;
                    if (r.id == id && r.brush == bi && (cur - v).lengthSquared() < 1e-3f)
                    {
                        selected = true;
                        break;
                    }
                }
                marker(b, vp, v, selected ? 4.f : 3.f, selected ? QColor(255, 60, 50) : QColor(255, 255, 255));
            }
    }
}
