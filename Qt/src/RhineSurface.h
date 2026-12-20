#pragma once
#include "Engine.h"
#include <QPointer>
#include <QQuickItem>

// No QQuickPaintedItem backing FBO. All scene graph state belongs to the render thread.
class RhineSurface : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(Engine* engine READ engine WRITE setEngine NOTIFY engineChanged)
public:
    explicit RhineSurface(QQuickItem *parent=nullptr);
    Engine *engine() const { return m_engine.data(); }
    void setEngine(Engine *engine);
signals:
    void engineChanged();
protected:
    QSGNode *updatePaintNode(QSGNode *,UpdatePaintNodeData *) override;
    void geometryChange(const QRectF &,const QRectF &) override;
private:
    void invalidate();
    QPointer<Engine> m_engine;
    QHash<QString,QImage> m_images;
#ifdef RHINE_ANDROID_DIAG
    quint64 m_v13Publish=0,m_v13Consumed=0,m_v13Merged=0;
#endif
    bool m_reset=true;
};
