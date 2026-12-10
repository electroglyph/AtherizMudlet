#pragma once

#include <QCache>
#include <QJsonObject>
#include <QPainterPath>
#include <QSize>
#include <QWidget>

#include <functional>
#include <optional>

class TAtherizMap : public QWidget
{
public:
    explicit TAtherizMap(QWidget* parent);
    void receive(const QString& message, const QJsonObject& payload);
    void setReaderMode(bool enabled);
    void reset();
    void reportSize(bool force = false);
    std::function<void(QSize)> sizeChanged;
    std::function<void(bool)> visibilityChanged;

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void changeEvent(QEvent*) override;

private:
    void updateVisibility();
    QSize cellSize() const;
    QSize gridSize() const;
    QCache<QString, std::optional<QPainterPath>> mOutlines{512};
    QCache<QString, std::optional<QPainterPath>> mBoldOutlines{512};
    QJsonObject mFrame;
    QJsonObject mPending;
    QSize mReportedSize;
    bool mWanted = false;
    bool mReader = false;
};
