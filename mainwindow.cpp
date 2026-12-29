#include "mainwindow.h"

#include "android/app/src/main/cpp/AudioImport.h"

#include <QActionGroup>
#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QDial>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHash>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QLabel>
#include <QListWidget>
#include <QMediaDevices>
#include <QMenu>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QRandomGenerator>
#include <QSet>
#include <QSettings>
#include <QSlider>
#include <QStandardPaths>
#include <QTimer>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QWidget>
#include <QtMath>

namespace
{
constexpr int TimerIntervalMs = 33; // ~30 fps smooth FFT and marquee updates.

QColor themeColor(const QJsonObject &theme, const char *name, const QColor &fallback)
{
    const QColor color(theme.value(QLatin1String(name)).toString());
    return color.isValid() ? color : fallback;
}

QColor blendColors(const QColor &a, const QColor &b, qreal t)
{
    const qreal clamped = qBound(0.0, t, 1.0);
    return QColor(
        qRound(a.red() + (b.red() - a.red()) * clamped),
        qRound(a.green() + (b.green() - a.green()) * clamped),
        qRound(a.blue() + (b.blue() - a.blue()) * clamped),
        qRound(a.alpha() + (b.alpha() - a.alpha()) * clamped)
    );
}

QPushButton *makeButton(const QString &text, const QString &name, QWidget *parent)
{
    auto *button = new QPushButton(text, parent);
    button->setObjectName(name);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

constexpr qint64 MaxPcmWriteChunkBytes = 32768; // Keep push writes small & backend-friendly
constexpr qint64 MaxPcmStderrBytes = 4096;
constexpr qint64 MaxPcmBufferBytes = 2 * 1024 * 1024;
constexpr qint64 EofPlayedToleranceUSecs = 250000;
constexpr qint64 EofIdleFallbackMs = 750;

struct PcmRuntimeState
{
    int generation = 0;
    bool processFinished = false;
    bool inPump = false;
    qsizetype pendingOffset = 0;
    qint64 totalBytesWritten = 0;
    qint64 lastProcessedUSecs = -1;
    QElapsedTimer idleTimer;
    QByteArray stderrTail;
};

QHash<const QObject *, PcmRuntimeState> &pcmStates()
{
    static QHash<const QObject *, PcmRuntimeState> states;
    return states;
}

PcmRuntimeState &pcmStateFor(const QObject *owner)
{
    return pcmStates()[owner];
}

void appendCappedStderr(QByteArray &tail, const QByteArray &chunk)
{
    if (chunk.isEmpty())
    {
        return;
    }
    tail.append(chunk);
    if (tail.size() > MaxPcmStderrBytes)
    {
        tail.remove(0, tail.size() - MaxPcmStderrBytes);
    }
}
}

/**
 * @brief Paints the outer receiver chassis with a brushed-metal finish.
 */
class ReceiverPanel final : public QWidget
{
public:
    explicit ReceiverPanel(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_OpaquePaintEvent);
    }

    void setTheme(const QJsonObject &theme)
    {
        theme_ = theme;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF area = rect();
        QLinearGradient gradient(area.topLeft(), area.bottomLeft());
        gradient.setColorAt(0, QColor(theme_.value("panelTop").toString("#353535")));
        gradient.setColorAt(1, QColor(theme_.value("panelBottom").toString("#1b1c1c")));
        painter.fillRect(area, gradient);

        const QColor edge(theme_.value("border").toString("#786342"));
        for (int y = 0; y < height(); y += 3)
        {
            const QColor grain = (y % 2 == 0) ? QColor(255, 255, 255, 9)
                                              : QColor(0, 0, 0, 12);
            painter.setPen(grain);
            painter.drawLine(0, y, width(), y);
        }
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(edge, 1));
        painter.drawRect(rect().adjusted(1, 1, -2, -2));

        const qreal radius = qBound(4.0, qMin(width(), height()) * 0.012, 7.5);
        const qreal offset = radius * 2.2;
        const QPointF screws[] = {
            {offset, offset}, {width() - offset, offset},
            {offset, height() - offset}, {width() - offset, height() - offset}};
        for (const QPointF &center : screws)
        {
            QRadialGradient screw(center - QPointF(radius * 0.25, radius * 0.3),
                                 radius * 1.8);
            screw.setColorAt(0, QColor("#787874"));
            screw.setColorAt(1, QColor("#1c1d1d"));
            painter.setPen(QPen(QColor("#111"), 1));
            painter.setBrush(screw);
            painter.drawEllipse(center, radius, radius);
            painter.setPen(QPen(QColor(8, 9, 9, 190), qMax(1.0, radius * 0.12)));
            painter.drawLine(center + QPointF(-radius * 0.42, radius * 0.42),
                             center + QPointF(radius * 0.42, -radius * 0.42));
        }
    }

private:
    QJsonObject theme_;
};

namespace
{
class ReceiverVolumeDial final : public QDial
{
public:
    explicit ReceiverVolumeDial(QWidget *parent = nullptr)
        : QDial(parent)
    {
        setRange(0, 100);
        setNotchesVisible(true);
        setWrapping(false);
    }

    void setAccent(const QColor &accent)
    {
        accent_ = accent;
        update();
    }

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton)
        {
            updateFromPoint(event->position());
            event->accept();
            return;
        }
        QDial::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (event->buttons().testFlag(Qt::LeftButton))
        {
            updateFromPoint(event->position());
            event->accept();
            return;
        }
        QDial::mouseMoveEvent(event);
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QPointF center = rect().center();
        const qreal radius = qMin(width(), height()) * 0.34;
        const qreal tickRadius = radius * 1.34;
        for (int index = 0; index <= 24; ++index)
        {
            const qreal angle = qDegreesToRadians(135.0 + index * 11.25);
            const qreal inner = tickRadius * (index % 3 == 0 ? 0.86 : 0.91);
            painter.setPen(QPen(index / 24.0 <= value() / 100.0
                                    ? accent_ : QColor(190, 169, 128, 100),
                                index % 3 == 0 ? 2.4 : 1.4));
            painter.drawLine(center + QPointF(qCos(angle) * inner, qSin(angle) * inner),
                             center + QPointF(qCos(angle) * tickRadius,
                                              qSin(angle) * tickRadius));
        }
        QLinearGradient rim(center - QPointF(radius, radius),
                            center + QPointF(radius, radius));
        rim.setColorAt(0, QColor("#181919"));
        rim.setColorAt(0.5, QColor("#6f6f6a"));
        rim.setColorAt(1, QColor("#141515"));
        painter.setPen(Qt::NoPen);
        painter.setBrush(rim);
        painter.drawEllipse(center, radius * 1.15, radius * 1.15);
        QRadialGradient face(center - QPointF(radius * 0.22, radius * 0.24),
                             radius * 1.5);
        face.setColorAt(0, QColor("#5b5b56"));
        face.setColorAt(0.55, QColor("#292a29"));
        face.setColorAt(1, QColor("#111212"));
        painter.setBrush(face);
        painter.drawEllipse(center, radius, radius);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(accent_, radius * 0.035));
        painter.drawEllipse(center, radius * 0.94, radius * 0.94);
        const qreal angle = qDegreesToRadians(135.0 + value() * 2.7);
        painter.setPen(QPen(QColor("#ebe2ca"), radius * 0.055));
        painter.drawLine(center, center + QPointF(qCos(angle) * radius * 0.7,
                                                  qSin(angle) * radius * 0.7));
        painter.setPen(Qt::NoPen);
        painter.setBrush(accent_);
        painter.drawEllipse(center, radius * 0.09, radius * 0.09);
    }

private:
    void updateFromPoint(const QPointF &point)
    {
        const qreal dx = point.x() - width() / 2.0;
        const qreal dy = point.y() - height() / 2.0;
        qreal angle = qRadiansToDegrees(qAtan2(dy, dx));
        if (angle < 0)
        {
            angle += 360.0;
        }
        qreal offset = angle - 135.0 + 360.0;
        if (offset >= 360.0)
        {
            offset -= 360.0;
        }
        setValue(qBound(0, qRound(offset / 270.0 * 100.0), 100));
    }

    QColor accent_ = QColor("#e3a64d");
};
}

CdDisplay::CdDisplay(QWidget *parent)
    : QWidget(parent)
    , levels_(SpectrumAnalyzer::BandCount, 0.0f)
    , peaks_(SpectrumAnalyzer::BandCount, 0.0f)
{
    setMinimumSize(440, 224);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize CdDisplay::sizeHint() const
{
    return QSize(680, 224);
}

QSize CdDisplay::minimumSizeHint() const
{
    return QSize(440, 224);
}

void CdDisplay::setPlaybackInfo(int track, int elapsed, int total, const QString &state)
{
    track_ = track;
    elapsed_ = qMax(0, elapsed);
    total_ = total;
    if (!state.isEmpty())
    {
        state_ = state;
    }
    update();
}

void CdDisplay::setState(const QString &state)
{
    state_ = state;
    update();
}

void CdDisplay::setSourceLabel(const QString &label)
{
    sourceLabel_ = label;
    update();
}

void CdDisplay::setTrackInfo(const QString &title, const QString &detail, const QString &format)
{
    if (title_ != title || detail_ != detail || format_ != format)
    {
        title_ = title;
        detail_ = detail;
        format_ = format;
        marqueeTimeMs_ = 0.0;
        update();
    }
}

void CdDisplay::setLiveMode(bool live)
{
    live_ = live;
    update();
}

void CdDisplay::setSpectrum(const QVector<float> &levels, const QVector<float> &peaks)
{
    levels_ = levels;
    peaks_ = peaks;
    update();
}

void CdDisplay::setTheme(const QJsonObject &theme)
{
    theme_ = theme;
    update();
}

bool CdDisplay::advanceMarquee(int deltaMs)
{
    marqueeTimeMs_ += deltaMs;
    const int innerW = qMax(140, width() - 280);
    QFont titleFont("sans-serif");
    titleFont.setPixelSize(18);
    titleFont.setWeight(QFont::Bold);
    QFont detailFont("sans-serif");
    detailFont.setPixelSize(12);
    detailFont.setWeight(QFont::Medium);
    QFont formatFont("sans-serif");
    formatFont.setPixelSize(10);
    formatFont.setWeight(QFont::DemiBold);
    formatFont.setLetterSpacing(QFont::AbsoluteSpacing, 1.1);

    const bool overflows =
        QFontMetrics(titleFont).horizontalAdvance(title_.toUpper()) > innerW
        || QFontMetrics(detailFont).horizontalAdvance(detail_.toUpper()) > innerW
        || QFontMetrics(formatFont).horizontalAdvance(format_.toUpper()) > innerW;
    if (overflows && marqueeTimeMs_ > 1200.0)
    {
        update();
        return true;
    }
    return false;
}

void CdDisplay::drawMarqueeText(QPainter &painter, const QRect &rect, const QFont &font,
                                const QColor &color, const QString &text, qreal timeMs)
{
    if (text.isEmpty() || rect.width() <= 0)
    {
        return;
    }
    painter.save();
    painter.setClipRect(rect);
    painter.setFont(font);
    painter.setPen(color);

    const QFontMetrics fm(font);
    const int textWidth = fm.horizontalAdvance(text);
    if (textWidth <= rect.width())
    {
        painter.drawText(rect, Qt::AlignLeft | Qt::AlignVCenter, text);
        painter.restore();
        return;
    }

    const QString spacer = "     ·     ";
    const int loopWidth = textWidth + fm.horizontalAdvance(spacer);
    constexpr qreal holdMs = 1300.0;
    constexpr qreal speedPxPerMs = 0.036; // Smooth ~36 px/s VFD roll.
    qreal scroll = 0.0;
    if (timeMs > holdMs && loopWidth > 0)
    {
        scroll = std::fmod((timeMs - holdMs) * speedPxPerMs, static_cast<qreal>(loopWidth));
    }
    const int x = rect.left() - qRound(scroll);
    painter.drawText(QRect(x, rect.top(), loopWidth * 2, rect.height()),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     text + spacer + text);
    painter.restore();
}

void CdDisplay::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    // Outer recessed bezel.
    const QRect frame = rect().adjusted(1, 1, -1, -1);
    const QColor border = themeColor(theme_, "border", QColor("#54544e"));
    const QColor accent = themeColor(theme_, "accent", QColor("#b8e88d"));
    const QColor lcd = themeColor(theme_, "lcdText", QColor("#c4e39e"));
    painter.setPen(QPen(border, 1));
    painter.setBrush(themeColor(theme_, "panelBottom", QColor("#181a1c")));
    painter.drawRoundedRect(frame, 8, 8);

    // Dark VFD glass cavity.
    const QRect glass = frame.adjusted(8, 8, -8, -8);
    QLinearGradient glassShade(glass.topLeft(), glass.bottomLeft());
    glassShade.setColorAt(0.0, themeColor(theme_, "lcdTop", QColor("#121a20")));
    glassShade.setColorAt(0.55, themeColor(theme_, "lcdBottom", QColor("#070b0f")));
    glassShade.setColorAt(1.0, themeColor(theme_, "lcdBottom", QColor("#05080b")));
    painter.setPen(QPen(border.darker(150), 1));
    painter.setBrush(glassShade);
    painter.drawRoundedRect(glass, 5, 5);

    // Faint phosphor scanlines for authentic vacuum-fluorescent depth.
    QColor scanline = lcd;
    scanline.setAlpha(12);
    painter.setPen(QPen(scanline, 1));
    for (int y = glass.top() + 3; y < glass.bottom() - 2; y += 3)
    {
        painter.drawLine(glass.left() + 2, y, glass.right() - 2, y);
    }

    // Subtle glass top specular highlight.
    QColor reflection(255, 255, 255, 28);
    painter.setPen(QPen(reflection, 1));
    painter.drawLine(glass.left() + 10, glass.top() + 2,
                     glass.right() - 10, glass.top() + 2);

    // Fonts.
    QFont labelFont("sans-serif");
    labelFont.setPixelSize(10);
    labelFont.setWeight(QFont::DemiBold);
    labelFont.setLetterSpacing(QFont::AbsoluteSpacing, 1.3);

    QFont stateFont("sans-serif");
    stateFont.setPixelSize(10);
    stateFont.setWeight(QFont::Bold);
    stateFont.setLetterSpacing(QFont::AbsoluteSpacing, 1.1);

    QFont titleFont("sans-serif");
    titleFont.setPixelSize(18);
    titleFont.setWeight(QFont::Bold);

    QFont detailFont("sans-serif");
    detailFont.setPixelSize(12);
    detailFont.setWeight(QFont::Medium);

    QFont formatFont("sans-serif");
    formatFont.setPixelSize(10);
    formatFont.setWeight(QFont::DemiBold);
    formatFont.setLetterSpacing(QFont::AbsoluteSpacing, 1.1);

    QFont trackDigits("monospace");
    trackDigits.setPixelSize(34);
    trackDigits.setWeight(QFont::DemiBold);
    trackDigits.setStyleHint(QFont::TypeWriter);

    QFont timeFont("monospace");
    timeFont.setPixelSize(22);
    timeFont.setWeight(QFont::DemiBold);
    timeFont.setStyleHint(QFont::TypeWriter);

    QFont freqFont("sans-serif");
    freqFont.setPixelSize(8);
    freqFont.setWeight(QFont::DemiBold);
    freqFont.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);

    const int padX = 16;
    const int leftX = glass.left() + padX;
    const int rightX = glass.right() - padX;

    // Row 1: Header source label + glowing state badge.
    const bool active = state_.compare("Playing", Qt::CaseInsensitive) == 0
                     || state_.compare("ON AIR", Qt::CaseInsensitive) == 0;
    const QColor indicator = active ? accent
                           : state_.compare("CONNECTING", Qt::CaseInsensitive) == 0 ? lcd
                           : state_.compare("ERROR", Qt::CaseInsensitive) == 0 ? QColor("#ff5f56")
                                                                                : QColor("#6e7885");
    const QString stateText = state_.toUpper();
    const QFontMetrics stateMetrics(stateFont);
    const int dotSize = 7;
    const int dotGap = 7;
    const int badgePadX = 9;
    const int stateWidth = badgePadX * 2 + dotSize + dotGap + stateMetrics.horizontalAdvance(stateText) + 2;
    const int topY = glass.top() + 9;
    const int topH = 20;
    const QRect badgeRect(rightX - stateWidth, topY, stateWidth, topH);

    QColor badgeBg = indicator;
    badgeBg.setAlpha(30);
    QColor badgeBorder = indicator;
    badgeBorder.setAlpha(115);
    painter.setBrush(badgeBg);
    painter.setPen(QPen(badgeBorder, 1));
    painter.drawRoundedRect(badgeRect, 10, 10);

    painter.setPen(Qt::NoPen);
    painter.setBrush(indicator);
    painter.drawEllipse(QRect(badgeRect.left() + badgePadX, badgeRect.top() + (topH - dotSize) / 2,
                              dotSize, dotSize));
    painter.setFont(stateFont);
    painter.setPen(lcd);
    painter.drawText(badgeRect.adjusted(badgePadX + dotSize + dotGap, 0, -badgePadX + 1, 0),
                     Qt::AlignRight | Qt::AlignVCenter, stateText);

    QColor dimLcd = lcd;
    dimLcd.setAlpha(185);
    painter.setFont(labelFont);
    painter.setPen(dimLcd);
    const int srcMaxW = qMax(0, badgeRect.left() - leftX - 12);
    painter.drawText(QRect(leftX, topY, srcMaxW, topH),
                     Qt::AlignLeft | Qt::AlignVCenter, sourceLabel_.toUpper());

    // Hairline divider under header.
    QColor divider = lcd;
    divider.setAlpha(28);
    painter.setPen(QPen(divider, 1));
    painter.drawLine(leftX, glass.top() + 34, rightX, glass.top() + 34);

    // Row 2: Unified track readout (Track # | Marquee Info | Elapsed / Remaining or LIVE).
    const int row2Top = glass.top() + 40;
    const int trackColW = 68;
    const int timersColW = 186;
    const int colGap = 16;

    // Left: Track number.
    painter.setFont(labelFont);
    painter.setPen(dimLcd);
    painter.drawText(QRect(leftX, row2Top, trackColW, 14), Qt::AlignLeft | Qt::AlignVCenter,
                     live_ ? "CH" : "TRACK");
    painter.setFont(trackDigits);
    painter.setPen(lcd);
    const QString trackText = track_ > 0
                                  ? QString("%1").arg(track_, 2, 10, QChar('0'))
                                  : QString("--");
    painter.drawText(QRect(leftX, row2Top + 16, trackColW, 44),
                     Qt::AlignLeft | Qt::AlignVCenter, trackText);

    // Subtle vertical separators.
    const int infoLeft = leftX + trackColW + colGap;
    const int timersLeft = rightX - timersColW;
    const int infoRight = timersLeft - colGap;
    painter.setPen(QPen(divider, 1));
    painter.drawLine(leftX + trackColW + colGap / 2, row2Top + 4,
                     leftX + trackColW + colGap / 2, row2Top + 60);
    painter.drawLine(timersLeft - colGap / 2, row2Top + 4,
                     timersLeft - colGap / 2, row2Top + 60);

    // Center: Marquee-scrolling Title, Detail, Format.
    const int infoW = qMax(0, infoRight - infoLeft);
    drawMarqueeText(painter, QRect(infoLeft, row2Top + 2, infoW, 24),
                    titleFont, lcd, title_.toUpper(), marqueeTimeMs_);
    QColor detailColor = lcd;
    detailColor.setAlpha(205);
    drawMarqueeText(painter, QRect(infoLeft, row2Top + 27, infoW, 18),
                    detailFont, detailColor, detail_.toUpper(), marqueeTimeMs_);
    QColor formatColor = accent;
    formatColor.setAlpha(220);
    drawMarqueeText(painter, QRect(infoLeft, row2Top + 47, infoW, 14),
                    formatFont, formatColor, format_.toUpper(), marqueeTimeMs_);

    // Right: Elapsed & Remaining (or LIVE).
    const int halfTimers = timersColW / 2;
    painter.setFont(labelFont);
    painter.setPen(dimLcd);
    painter.drawText(QRect(timersLeft, row2Top, halfTimers, 14),
                     Qt::AlignLeft | Qt::AlignVCenter, "ELAPSED");
    painter.drawText(QRect(timersLeft + halfTimers, row2Top, halfTimers, 14),
                     Qt::AlignLeft | Qt::AlignVCenter, live_ ? "STREAM" : "REMAIN");

    painter.setFont(timeFont);
    painter.setPen(lcd);
    painter.drawText(QRect(timersLeft, row2Top + 18, halfTimers, 38),
                     Qt::AlignLeft | Qt::AlignVCenter, MainWindow::formatTime(elapsed_));
    if (live_)
    {
        painter.setPen(active ? accent : dimLcd);
        painter.drawText(QRect(timersLeft + halfTimers, row2Top + 18, halfTimers, 38),
                         Qt::AlignLeft | Qt::AlignVCenter, "LIVE");
    }
    else
    {
        painter.setPen(lcd);
        const int remain = total_ > 0 ? qMax(0, total_ - elapsed_) : 0;
        painter.drawText(QRect(timersLeft + halfTimers, row2Top + 18, halfTimers, 38),
                         Qt::AlignLeft | Qt::AlignVCenter, MainWindow::formatTime(remain));
    }

    // Hairline divider above FFT spectrum.
    const int chartDividerY = glass.top() + 112;
    painter.setPen(QPen(divider, 1));
    painter.drawLine(leftX, chartDividerY, rightX, chartDividerY);

    // Row 3: Full-width 24-band real-time FFT spectrum analyzer with peak-hold caps.
    const int bands = SpectrumAnalyzer::BandCount;
    const int chartTop = chartDividerY + 10;
    const int chartBottom = glass.bottom() - 20;
    const int chartHeight = qMax(36, chartBottom - chartTop);
    const int chartWidth = rightX - leftX;
    const int barGap = 4;
    const int barWidth = qMax(4, (chartWidth - (bands - 1) * barGap) / bands);
    const int totalBarsWidth = bands * barWidth + (bands - 1) * barGap;
    const int chartLeft = leftX + (chartWidth - totalBarsWidth) / 2;
    const int segments = 12;
    const int segGap = 2;
    const qreal segHeight = qMax(2.0, (chartHeight - (segments - 1) * segGap) / static_cast<qreal>(segments));

    QColor unlitSeg = lcd;
    unlitSeg.setAlpha(22);

    for (int band = 0; band < bands; ++band)
    {
        const float level = band < levels_.size() ? qBound(0.0f, levels_[band], 1.0f) : 0.0f;
        const float peak = band < peaks_.size() ? qBound(0.0f, peaks_[band], 1.0f) : 0.0f;
        const int litCount = qRound(level * segments);
        const int peakIdx = peak > 0.02f ? qBound(0, static_cast<int>(peak * segments) - 1, segments - 1) : -1;
        const int bx = chartLeft + band * (barWidth + barGap);

        for (int seg = 0; seg < segments; ++seg)
        {
            const qreal sy = chartBottom - (seg + 1) * segHeight - seg * segGap;
            const QRectF segRect(bx, sy, barWidth, segHeight);
            painter.setPen(Qt::NoPen);
            if (seg < litCount)
            {
                const qreal ratio = static_cast<qreal>(seg) / qMax(1, segments - 1);
                painter.setBrush(blendColors(accent, lcd, ratio * 0.72));
                painter.drawRoundedRect(segRect, 1.5, 1.5);
            }
            else if (seg == peakIdx)
            {
                QColor peakColor = lcd;
                peakColor.setAlpha(230);
                painter.setBrush(peakColor);
                painter.drawRoundedRect(segRect, 1.5, 1.5);
            }
            else
            {
                painter.setBrush(unlitSeg);
                painter.drawRoundedRect(segRect, 1.5, 1.5);
            }
        }
    }

    // Frequency scale labels along the bottom glass edge.
    static const struct { int band; const char *label; } freqMarks[] = {
        {0, "45"}, {4, "120"}, {8, "320"}, {12, "850"},
        {16, "2.2k"}, {20, "6k"}, {23, "16k"}
    };
    QColor freqColor = lcd;
    freqColor.setAlpha(125);
    painter.setFont(freqFont);
    painter.setPen(freqColor);
    for (const auto &mark : freqMarks)
    {
        const int cx = chartLeft + mark.band * (barWidth + barGap) + barWidth / 2;
        painter.drawText(QRect(cx - 18, chartBottom + 4, 36, 12),
                         Qt::AlignCenter, QLatin1String(mark.label));
    }
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle("NOVA · Digital Audio System");
    setMinimumSize(720, 748);

    QFile themeFile(":/themes.json");
    if (!themeFile.open(QIODevice::ReadOnly))
    {
        qFatal("Could not load the bundled theme catalog.");
    }
    const QJsonArray themes = QJsonDocument::fromJson(themeFile.readAll()).array();
    if (themes.isEmpty())
    {
        qFatal("The bundled theme catalog is empty.");
    }

    panel_ = new ReceiverPanel(this);
    panel_->setObjectName("panel");
    auto *layout = new QVBoxLayout(panel_);
    layout->setContentsMargins(20, 12, 20, 10);
    layout->setSpacing(6);

    auto *header = new QHBoxLayout;
    auto *emblem = new QLabel("N", panel_);
    emblem->setObjectName("emblem");
    emblem->setAlignment(Qt::AlignCenter);
    header->addWidget(emblem);
    header->addSpacing(10);
    auto *brand = new QLabel("NOVA", panel_);
    brand->setObjectName("brand");
    header->addWidget(brand);
    auto *productMark = new QLabel("DIGITAL AUDIO SYSTEM  /  CD-01", panel_);
    productMark->setObjectName("productMark");
    productMark->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    themeSelector_ = new QComboBox(panel_);
    themeSelector_->setObjectName("themeSelector");
    for (const QJsonValue &entry : themes)
    {
        const QJsonObject object = entry.toObject();
        themeSelector_->addItem(object.value("name").toString(),
                                object.value("id").toString());
    }
    header->addStretch();
    header->addWidget(productMark);
    header->addSpacing(16);
    header->addWidget(themeSelector_);
    layout->addLayout(header);

    // Unified Vacuum Fluorescent Display (replaces separate track card & metadata label).
    display_ = new CdDisplay(panel_);
    layout->addWidget(display_);

    // Slim integrated seek bar right under the VFD.
    auto *timelineRow = new QHBoxLayout;
    timelineRow->setContentsMargins(4, 0, 4, 2);
    timelineRow->setSpacing(8);
    elapsed_ = new QLabel("00:00", panel_);
    elapsed_->setObjectName("timelineLabel");
    duration_ = new QLabel("00:00", panel_);
    duration_->setObjectName("timelineLabel");
    positionSlider_ = new QSlider(Qt::Horizontal, panel_);
    positionSlider_->setRange(0, 1000);
    positionSlider_->setEnabled(false);
    timelineRow->addWidget(elapsed_);
    timelineRow->addWidget(positionSlider_, 1);
    timelineRow->addWidget(duration_);
    layout->addLayout(timelineRow);

    auto *sourceRow = new QHBoxLayout;
    modeButton_ = makeButton("OPEN INTERNET RADIO", "featureButton", panel_);
    loadAudio_ = makeButton("OPEN AUDIO / IMAGE", "featureButton", panel_);
    sourceRow->addWidget(modeButton_, 1);
    sourceRow->addWidget(loadAudio_, 1);
    layout->addLayout(sourceRow);

    radioSelectors_ = new QWidget(panel_);
    auto *radioRow = new QHBoxLayout(radioSelectors_);
    radioRow->setContentsMargins(0, 0, 0, 0);
    radioRow->setSpacing(6);
    countrySelector_ = new QComboBox(radioSelectors_);
    stateSelector_ = new QComboBox(radioSelectors_);
    citySelector_ = new QComboBox(radioSelectors_);
    for (QComboBox *selector : {countrySelector_, stateSelector_, citySelector_})
    {
        selector->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        selector->setMinimumContentsLength(10);
    }
    countrySelector_->addItem("Select country");
    stateSelector_->addItem("Select state");
    stateSelector_->setEnabled(false);
    citySelector_->addItem("All cities");
    citySelector_->setEnabled(false);
    auto makeRadioField = [this](const QString &labelText, QComboBox *selector) {
        auto *box = new QWidget(radioSelectors_);
        auto *col = new QVBoxLayout(box);
        col->setContentsMargins(0, 0, 0, 0);
        col->setSpacing(2);
        auto *lbl = new QLabel(labelText, box);
        lbl->setObjectName("productMark");
        col->addWidget(lbl);
        col->addWidget(selector);
        return box;
    };
    radioRow->addWidget(makeRadioField("COUNTRY", countrySelector_), 1);
    radioRow->addWidget(makeRadioField("STATE", stateSelector_), 1);
    radioRow->addWidget(makeRadioField("CITY", citySelector_), 1);
    radioSelectors_->hide();
    layout->addWidget(radioSelectors_);

    radioRetry_ = makeButton("RETRY RADIO SEARCH", "featureButton", panel_);
    radioRetry_->hide();
    layout->addWidget(radioRetry_);

    auto *libraryHeader = new QHBoxLayout;
    libraryHeading_ = new QLabel("YOUR LIBRARY", panel_);
    libraryHeading_->setObjectName("productMark");
    libraryCount_ = new QLabel("0 TRACKS", panel_);
    libraryCount_->setObjectName("productMark");
    libraryCount_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    libraryHeader->addWidget(libraryHeading_);
    libraryHeader->addStretch();
    libraryHeader->addWidget(libraryCount_);
    layout->addLayout(libraryHeader);

    playlist_ = new QListWidget(panel_);
    playlist_->setObjectName("playlist");
    playlist_->setMinimumHeight(100);
    playlist_->setAlternatingRowColors(true);
    layout->addWidget(playlist_, 1);

    auto *transport = new QHBoxLayout;
    transport->setContentsMargins(4, 2, 4, 0);
    transport->setSpacing(8);
    auto *previous = makeButton("|◀", "transportButton", panel_);
    playPause_ = makeButton("▶", "playButton", panel_);
    auto *stopButton = makeButton("■", "transportButton", panel_);
    auto *next = makeButton("▶|", "transportButton", panel_);
    repeat_ = makeButton("REPEAT ALL", "featureButton", panel_);
    repeat_->setCheckable(true);
    shuffle_ = makeButton("SHUFFLE", "featureButton", panel_);
    shuffle_->setCheckable(true);
    equalizer_ = makeButton("EQ  ·  FLAT", "featureButton", panel_);
    transport->addWidget(previous);
    transport->addWidget(playPause_, 1);
    transport->addWidget(stopButton);
    transport->addWidget(next);
    auto *controlColumn = new QVBoxLayout;
    controlColumn->addLayout(transport);
    auto *features = new QHBoxLayout;
    features->addWidget(repeat_);
    features->addWidget(shuffle_);
    features->addWidget(equalizer_);
    controlColumn->addLayout(features);
    volumeDial_ = new ReceiverVolumeDial(panel_);
    volumeDial_->setRange(0, 100);
    volumeDial_->setValue(72);
    volumeDial_->setMinimumSize(82, 82);
    volumeDial_->setMaximumSize(96, 96);
    volumeDial_->setNotchesVisible(true);
    volumeDial_->setWrapping(false);
    volumeDial_->setObjectName("volumeDial");
    static_cast<ReceiverVolumeDial *>(volumeDial_)->setAccent(
        QColor(theme_.value("accent").toString("#e3a64d")));
    volumeValue_ = new QLabel("72%", panel_);
    volumeValue_->setObjectName("volumeValue");
    auto *volumeColumn = new QVBoxLayout;
    auto *volumeLabel = new QLabel("VOLUME", panel_);
    volumeLabel->setObjectName("productMark");
    volumeLabel->setAlignment(Qt::AlignCenter);
    volumeColumn->addWidget(volumeLabel);
    volumeColumn->addWidget(volumeDial_, 0, Qt::AlignCenter);
    volumeColumn->addWidget(volumeValue_, 0, Qt::AlignCenter);
    auto *controlDeck = new QHBoxLayout;
    controlDeck->addLayout(controlColumn, 1);
    controlDeck->addLayout(volumeColumn);
    layout->addLayout(controlDeck);

    status_ = new QLabel("READY", panel_);
    status_->setObjectName("status");
    status_->setMinimumHeight(20);
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    layout->addWidget(status_);
    setCentralWidget(panel_);

    network_ = new QNetworkAccessManager(this);

    renderTimer_ = new QTimer(this);
    renderTimer_->setInterval(TimerIntervalMs);
    connect(renderTimer_, &QTimer::timeout, this, [this] {
        if (sourceMode_ != SourceMode::Disc)
        {
            pumpPcmAudio();
            const bool isPlaying = pcmActive_ && !pcmPaused_ && pcmAudioSink_
                                && pcmAudioSink_->state() == QAudio::ActiveState;
            spectrum_.compute(isPlaying);
            display_->setSpectrum(spectrum_.levels(), spectrum_.peaks());
            if (pcmAudioSink_ && (pcmActive_ || pcmPaused_))
            {
                const qint64 playedMs = pcmAudioSink_->processedUSecs() / 1000;
                const qint64 totalElapsedMs = pcmIsLive_ ? playedMs : (localSeekBaseMs_ + playedMs);
                const int elapsedSec = static_cast<int>(totalElapsedMs / 1000);
                if (elapsedSec != lastDisplayedSecond_)
                {
                    lastDisplayedSecond_ = elapsedSec;
                    const int totalSec = pcmIsLive_ ? -1 : static_cast<int>(localDurationMs_ / 1000);
                    const int trackNum = pcmIsLive_ ? (radioIndex_ + 1) : (currentLocalIndex_ + 1);
                    display_->setPlaybackInfo(trackNum, elapsedSec, totalSec,
                                              pcmPaused_ ? "Paused"
                                                         : (pcmIsLive_ ? "ON AIR" : "Playing"));
                    elapsed_->setText(formatTime(elapsedSec));
                    if (!pcmIsLive_ && localDurationMs_ > 0 && !positionSlider_->isSliderDown())
                    {
                        positionSlider_->setValue(static_cast<int>(
                            qMin(totalElapsedMs, localDurationMs_) * 1000 / localDurationMs_));
                    }
                }
            }
        }
        else if (!playing_)
        {
            spectrum_.compute(false);
            display_->setSpectrum(spectrum_.levels(), spectrum_.peaks());
        }
        display_->advanceMarquee(TimerIntervalMs);
    });
    renderTimer_->start();

    connect(themeSelector_, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int index) {
        if (index >= 0)
        {
            applyTheme(themeSelector_->itemData(index).toString());
        }
    });
    connect(modeButton_, &QPushButton::clicked, this, [this] {
        const SourceMode nextMode = sourceMode_ == SourceMode::Local ? SourceMode::Radio
                                    : sourceMode_ == SourceMode::Radio ? SourceMode::Disc
                                                                       : SourceMode::Local;
        setSourceMode(nextMode);
    });
    connect(loadAudio_, &QPushButton::clicked, this, &MainWindow::openAudioFiles);
    connect(radioRetry_, &QPushButton::clicked, this, [this] {
        if (radioRetryAction_)
        {
            radioRetryAction_();
        }
    });
    connect(countrySelector_, &QComboBox::currentTextChanged, this, [this](const QString &country) {
        if (sourceMode_ == SourceMode::Radio && countrySelector_->currentIndex() > 0)
        {
            loadStates(country);
        }
    });
    connect(stateSelector_, &QComboBox::currentTextChanged, this, [this](const QString &state) {
        if (sourceMode_ == SourceMode::Radio && stateSelector_->currentIndex() > 0
            && countrySelector_->currentIndex() > 0)
        {
            const QString country = countrySelector_->currentText();
            loadCities(country, state);
            loadStations(country, state);
        }
    });
    connect(citySelector_, &QComboBox::activated, this, [this](int index) {
        if (sourceMode_ != SourceMode::Radio || countrySelector_->currentIndex() <= 0
            || stateSelector_->currentIndex() <= 0)
        {
            return;
        }
        const QString country = countrySelector_->currentText();
        const QString state = stateSelector_->currentText();
        const QString city = index > 0 ? citySelector_->itemText(index) : QString();
        loadStations(country, state, city);
    });
    connect(playlist_, &QListWidget::currentRowChanged, this, [this](int index) {
        if (index < 0)
        {
            return;
        }
        if (sourceMode_ == SourceMode::Radio)
        {
            playRadioStation(index);
        }
        else if (sourceMode_ == SourceMode::Local)
        {
            playLocalTrack(index);
        }
    });
    connect(previous, &QPushButton::clicked, this, [this] {
        if (sourceMode_ == SourceMode::Disc)
        {
            player_.previousTrack();
        }
        else if (sourceMode_ == SourceMode::Radio)
        {
            skipRadio(-1);
        }
        else if (sourceMode_ == SourceMode::Local && playlist_->count() > 0)
        {
            const int current = playlist_->currentRow();
            const int previousIndex = current < 0 ? 0
                                      : current == 0 ? playlist_->count() - 1
                                                     : current - 1;
            if (previousIndex == current)
            {
                playLocalTrack(previousIndex);
            }
            else
            {
                playlist_->setCurrentRow(previousIndex);
            }
        }
    });
    connect(playPause_, &QPushButton::clicked, this, [this] {
        if (sourceMode_ == SourceMode::Disc)
        {
            playing_ = !playing_;
            if (playing_)
            {
                player_.play();
                playPause_->setText("Ⅱ");
            }
            else
            {
                player_.pause();
                playPause_->setText("▶");
            }
            return;
        }
        if (pcmAudioSink_ && pcmActive_)
        {
            if (pcmPaused_)
            {
                pcmAudioSink_->resume();
                pcmPaused_ = false;
                playPause_->setText("Ⅱ");
                const QString activeState = pcmIsLive_ ? "ON AIR" : "Playing";
                status_->setText(activeState.toUpper());
                display_->setState(activeState);
            }
            else
            {
                pcmAudioSink_->suspend();
                pcmPaused_ = true;
                playPause_->setText("▶");
                status_->setText("PAUSED");
                display_->setState("Paused");
            }
            return;
        }
        if (sourceMode_ == SourceMode::Local && playlist_->count() > 0)
        {
            const int target = playlist_->currentRow() >= 0 ? playlist_->currentRow() : 0;
            if (playlist_->currentRow() != target)
            {
                playlist_->setCurrentRow(target);
            }
            else
            {
                playLocalTrack(target);
            }
        }
        else if (sourceMode_ == SourceMode::Radio)
        {
            if (radioIndex_ >= 0 && radioIndex_ < radioStations_.size())
            {
                playRadioStation(radioIndex_);
            }
            else
            {
                status_->setText("CHOOSE A COUNTRY AND STATE, THEN SKIP TO A STATION");
            }
        }
        else
        {
            status_->setText("OPEN WAV, MP3, FLAC, CUE/BIN OR ISO");
        }
    });
    connect(stopButton, &QPushButton::clicked, this, [this] {
        playing_ = false;
        playPause_->setText("▶");
        spectrum_.reset();
        display_->setSpectrum(spectrum_.levels(), spectrum_.peaks());
        if (sourceMode_ == SourceMode::Disc)
        {
            player_.stop();
        }
        else
        {
            stopPcmPipeline();
            localSeekBaseMs_ = 0;
            lastDisplayedSecond_ = -1;
            status_->setText("STOPPED");
            positionSlider_->setValue(0);
            elapsed_->setText("00:00");
            display_->setPlaybackInfo(
                sourceMode_ == SourceMode::Radio ? (radioIndex_ + 1) : (currentLocalIndex_ + 1),
                0, pcmIsLive_ ? -1 : static_cast<int>(localDurationMs_ / 1000), "STOPPED");
        }
    });
    connect(next, &QPushButton::clicked, this, [this] {
        if (sourceMode_ == SourceMode::Disc)
        {
            player_.nextTrack();
        }
        else if (sourceMode_ == SourceMode::Radio)
        {
            skipRadio(1);
        }
        else if (sourceMode_ == SourceMode::Local && playlist_->count() > 0)
        {
            const int nextIndex = shuffleEnabled_
                                      ? nextShuffledIndex(playlist_->count(),
                                                          playlist_->currentRow())
                                      : (playlist_->currentRow() + 1) % playlist_->count();
            if (nextIndex == playlist_->currentRow())
            {
                playLocalTrack(nextIndex);
            }
            else
            {
                playlist_->setCurrentRow(nextIndex);
            }
        }
    });
    connect(repeat_, &QPushButton::toggled, this, [this](bool enabled) {
        repeatAll_ = enabled;
        player_.setRepeat(enabled);
        status_->setText(enabled ? "REPEAT ALL ENABLED" : "READY");
    });
    connect(shuffle_, &QPushButton::toggled, this, [this](bool enabled) {
        shuffleEnabled_ = enabled;
        shuffleQueue_.clear();
        if (enabled)
        {
            for (int index = 0; index < audioFiles_.size(); ++index)
            {
                if (index != playlist_->currentRow())
                {
                    shuffleQueue_.push_back(index);
                }
            }
            for (int index = shuffleQueue_.size() - 1; index > 0; --index)
            {
                const int other = QRandomGenerator::global()->bounded(index + 1);
                shuffleQueue_.swapItemsAt(index, other);
            }
        }
        status_->setText(enabled ? "SHUFFLE ENABLED" : "SHUFFLE DISABLED");
        QSettings().setValue("playback/shuffle", enabled);
    });
    connect(equalizer_, &QPushButton::clicked, this, &MainWindow::chooseEqualizerPreset);
    connect(volumeDial_, &QDial::valueChanged, this, [this](int value) {
        const qreal normalized = value / 100.0;
        if (pcmAudioSink_)
        {
            pcmAudioSink_->setVolume(normalized);
        }
        player_.setVolume(value);
        volumeValue_->setText(QString("%1%").arg(value));
    });
    connect(volumeDial_, &QDial::sliderReleased, this, [this] {
        QSettings().setValue("playback/volume", volumeDial_->value());
    });
    connect(positionSlider_, &QSlider::sliderMoved, this, [this](int value) {
        if (sourceMode_ == SourceMode::Local && localDurationMs_ > 0)
        {
            const int sec = static_cast<int>(localDurationMs_ * value / 1000 / 1000);
            elapsed_->setText(formatTime(sec));
        }
    });
    connect(positionSlider_, &QSlider::sliderReleased, this, [this] {
        if (sourceMode_ == SourceMode::Local && localDurationMs_ > 0
            && currentLocalIndex_ >= 0 && currentLocalIndex_ < audioFiles_.size())
        {
            const qint64 targetMs = localDurationMs_ * positionSlider_->value() / 1000;
            startPcmPipeline(audioFiles_.at(currentLocalIndex_), targetMs, false);
        }
    });

    connect(&player_, &PlayerThread::playbackInfoChanged, this,
            [this](int track, int elapsed, int total, const QString &state) {
                if (sourceMode_ == SourceMode::Disc)
                {
                    libraryCount_->setText(QString("TRACK %1").arg(track, 2, 10, QChar('0')));
                    elapsed_->setText(formatTime(elapsed));
                    duration_->setText(formatTime(total));
                    display_->setPlaybackInfo(track, elapsed, total, state);
                }
            });
    connect(&player_, &PlayerThread::spectrumChanged, this,
            [this](const QVector<float> &levels, const QVector<float> &peaks) {
                if (sourceMode_ == SourceMode::Disc)
                {
                    display_->setSpectrum(levels, peaks);
                }
            });
    connect(&player_, &PlayerThread::statusChanged, this, [this](const QString &status) {
        if (sourceMode_ != SourceMode::Disc)
        {
            return;
        }
        status_->setText(status.toUpper());
        display_->setState(status);
        if (status == "Playing")
        {
            playing_ = true;
            playPause_->setText("Ⅱ");
        }
        else if (status == "Paused" || status == "Stopped" || status == "Disc finished")
        {
            playing_ = false;
            playPause_->setText("▶");
        }
    });
    connect(&player_, &PlayerThread::errorOccurred, this, [this](const QString &message) {
        if (sourceMode_ == SourceMode::Disc)
        {
            status_->setText(message);
            display_->setState("ERROR");
        }
    });

    const QString savedTheme = QSettings().value("appearance/theme", "graphite").toString();
    const int savedIndex = themeSelector_->findData(savedTheme);
    themeSelector_->setCurrentIndex(savedIndex >= 0 ? savedIndex : 0);
    applyTheme(themeSelector_->currentData().toString());
    const int savedVolume = QSettings().value("playback/volume", 72).toInt();
    const QStringList equalizerPresets{"Flat", "Bass Boost", "Warm", "Vocal", "Bright"};
    equalizerPreset_ = QSettings().value("playback/equalizer", "Flat").toString();
    if (!equalizerPresets.contains(equalizerPreset_))
    {
        equalizerPreset_ = "Flat";
    }
    equalizer_->setText(QString("EQ  ·  %1").arg(equalizerPreset_.toUpper()));
    equalizer_->setStyleSheet(equalizerPreset_ == "Flat"
                                  ? QString()
                                  : QString("QPushButton { background: %1; }")
                                        .arg(theme_.value("accent").toString()));
    player_.setEqualizerPreset(equalizerPresets.indexOf(equalizerPreset_));
    volumeDial_->setValue(qBound(0, savedVolume, 100));
    player_.setVolume(volumeDial_->value());
    shuffle_->setChecked(QSettings().value("playback/shuffle", false).toBool());
    setSourceMode(SourceMode::Local);
}

MainWindow::~MainWindow()
{
    ++pipelineGeneration_;
    ++probeGeneration_;
    stopPcmPipeline();
    if (probeProcess_)
    {
        probeProcess_->kill();
        probeProcess_->waitForFinished();
    }
    player_.requestInterruption();
    player_.wait();
}

QString MainWindow::formatTime(int seconds)
{
    const int safe = qMax(0, seconds);
    return QString("%1:%2")
        .arg(safe / 60, 2, 10, QChar('0'))
        .arg(safe % 60, 2, 10, QChar('0'));
}

void MainWindow::applyTheme(const QString &id)
{
    QFile themeFile(":/themes.json");
    if (!themeFile.open(QIODevice::ReadOnly))
    {
        status_->setText("THEME CATALOG UNAVAILABLE");
        return;
    }
    const QJsonArray themes = QJsonDocument::fromJson(themeFile.readAll()).array();
    for (const QJsonValue &entry : themes)
    {
        const QJsonObject candidate = entry.toObject();
        if (candidate.value("id").toString() == id)
        {
            theme_ = candidate;
            break;
        }
    }
    if (theme_.isEmpty())
    {
        status_->setText("THEME COULD NOT BE LOADED");
        return;
    }
    const QString panelTop = theme_.value("panelTop").toString();
    const QString panelBottom = theme_.value("panelBottom").toString();
    const QString buttonTop = theme_.value("buttonTop").toString();
    const QString buttonBottom = theme_.value("buttonBottom").toString();
    const QString text = theme_.value("text").toString();
    const QString border = theme_.value("border").toString();
    const QString accent = theme_.value("accent").toString();
    QString style = R"(
        QWidget#panel { color: %TEXT%; }
        QLabel#emblem {
            color: %PANELTOP%;
            background: %ACCENT%;
            border: 1px solid %BORDER%;
            border-radius: 21px;
            min-width: 42px; max-width: 42px;
            min-height: 42px; max-height: 42px;
            font-size: 19px; font-weight: bold;
        }
        QLabel#brand { color: %TEXT%; font-size: 23px; font-weight: 900; letter-spacing: 5px; }
        QLabel#productMark { color: %TEXT%; font-size: 9px; font-weight: bold; letter-spacing: 1.5px; }
        QLabel#timelineLabel, QLabel#volumeValue { color: %TEXT%; font-size: 9px; font-weight: bold; }
        QLabel#status { color: %TEXT%; font-size: 9px; font-weight: bold; letter-spacing: 1.2px; padding: 4px 2px; }
        QPushButton, QComboBox {
            color: %TEXT%;
            border: 1px solid %BORDER%;
            border-radius: 9px;
            padding: 5px 10px;
            background: qlineargradient(x1:0,y1:0,x2:0,y2:1,
                                        stop:0 %BUTTONTOP%, stop:1 %BUTTONBOTTOM%);
            font-weight: bold;
        }
        QPushButton:hover, QComboBox:hover {
            border-color: %ACCENT%;
            background: qlineargradient(x1:0,y1:0,x2:0,y2:1,
                                        stop:0 %PANELTOP%, stop:1 %BUTTONTOP%);
        }
        QPushButton:pressed, QPushButton:checked {
            background: %BUTTONBOTTOM%;
            border-color: %ACCENT%;
        }
        QPushButton#playButton {
            min-width: 96px; min-height: 44px; color: %ACCENT%; font-size: 21px;
            border-radius: 7px;
        }
        QPushButton#transportButton { min-width: 58px; min-height: 36px; font-size: 17px; }
        QPushButton#featureButton { min-height: 20px; padding: 5px 10px; font-size: 9px; letter-spacing: 1px; }
        QSlider::groove:horizontal { height: 4px; background: %BORDER%; border-radius: 2px; }
        QSlider::sub-page:horizontal { background: %ACCENT%; border-radius: 2px; }
        QSlider::handle:horizontal {
            width: 12px; margin: -5px 0; border-radius: 6px;
            background: %ACCENT%; border: 1px solid %BORDER%;
        }
        QDial { background: transparent; }
        QListWidget {
            color: %TEXT%; background: %PANELBOTTOM%; alternate-background-color: %PANELTOP%;
            border: 1px solid %BORDER%; border-radius: 10px; padding: 4px;
            selection-background-color: %ACCENT%; selection-color: %PANELTOP%;
        }
        QComboBox QAbstractItemView {
            color: %TEXT%; background: %PANELTOP%; selection-background-color: %ACCENT%;
            selection-color: %PANELTOP%; border: 1px solid %BORDER%;
        }
    )";
    const QList<QPair<QString, QString>> substitutions = {
        {"%PANELTOP%", panelTop}, {"%PANELBOTTOM%", panelBottom},
        {"%BUTTONTOP%", buttonTop}, {"%BUTTONBOTTOM%", buttonBottom},
        {"%TEXT%", text}, {"%BORDER%", border}, {"%ACCENT%", accent}};
    for (const auto &substitution : substitutions)
    {
        style.replace(substitution.first, substitution.second);
    }
    panel_->setStyleSheet(style);
    panel_->setTheme(theme_);
    display_->setTheme(theme_);
    static_cast<ReceiverVolumeDial *>(volumeDial_)->setAccent(QColor(accent));
    equalizer_->setStyleSheet(equalizerPreset_ == "Flat"
                                  ? QString()
                                  : QString("QPushButton { background: %1; }").arg(accent));
    QSettings().setValue("appearance/theme", id);
}

void MainWindow::setSourceMode(SourceMode mode)
{
    stopPcmPipeline();
    ++probeGeneration_;
    if (probeProcess_)
    {
        probeProcess_->kill();
        probeProcess_->waitForFinished();
        probeProcess_->deleteLater();
        probeProcess_ = nullptr;
    }
    if (sourceMode_ == SourceMode::Disc && mode != SourceMode::Disc)
    {
        player_.stop();
    }
    ++radioRequestGeneration_;
    ++cityLookupGeneration_;
    radioRetryAction_ = {};
    radioRetry_->hide();
    playing_ = false;
    playPause_->setText("▶");
    sourceMode_ = mode;
    playlist_->clear();
    radioIndex_ = -1;
    currentLocalIndex_ = -1;
    localDurationMs_ = 0;
    localSeekBaseMs_ = 0;
    lastDisplayedSecond_ = -1;
    positionSlider_->setValue(0);
    positionSlider_->setEnabled(false);
    elapsed_->setText("00:00");
    spectrum_.reset();
    display_->setSpectrum(spectrum_.levels(), spectrum_.peaks());

    if (mode == SourceMode::Disc)
    {
        modeButton_->setText("OPEN LOCAL AUDIO");
        radioSelectors_->hide();
        loadAudio_->show();
        repeat_->show();
        shuffle_->hide();
        duration_->setText("00:00");
        libraryHeading_->setText("CD TRACKS");
        libraryCount_->setText("PHYSICAL DISC");
        display_->setLiveMode(false);
        display_->setSourceLabel("VFD  ·  CD-01 DRIVE");
        display_->setTrackInfo("Audio CD", "Physical optical disc drive",
                               "CD DIGITAL AUDIO  ·  44.1 KHZ  ·  16-BIT  ·  " + formatEqTag());
        display_->setPlaybackInfo(0, 0, 0, "READY");
        status_->setText("CD DRIVE  ·  INITIALIZING");
        player_.play();
        if (!player_.isRunning())
        {
            player_.start();
        }
        return;
    }
    if (mode == SourceMode::Local)
    {
        modeButton_->setText("OPEN INTERNET RADIO");
        radioSelectors_->hide();
        loadAudio_->show();
        repeat_->show();
        shuffle_->show();
        duration_->setText("00:00");
        libraryHeading_->setText("YOUR LIBRARY");
        refreshLocalPlaylist();
        display_->setLiveMode(false);
        display_->setSourceLabel("VFD  ·  LOCAL AUDIO");
        display_->setTrackInfo("Nothing playing",
                               audioFiles_.isEmpty() ? "Open WAV, MP3, FLAC, CUE/BIN or ISO to start"
                                                     : "Select a track from your library",
                               "DIGITAL AUDIO  ·  " + formatEqTag());
        display_->setPlaybackInfo(0, 0, 0, "LOCAL LIBRARY");
        status_->setText(audioFiles_.isEmpty() ? "OPEN WAV, MP3, FLAC, CUE OR ISO"
                                               : "LOCAL LIBRARY  ·  SELECT A TRACK");
        return;
    }

    modeButton_->setText("BACK TO LOCAL AUDIO");
    radioSelectors_->show();
    loadAudio_->hide();
    repeat_->hide();
    shuffle_->show();
    duration_->setText("LIVE");
    libraryHeading_->setText("RADIO STATIONS");
    libraryCount_->setText("0 STATIONS");
    countrySelector_->clear();
    countrySelector_->addItem("Loading countries...");
    stateSelector_->clear();
    stateSelector_->addItem("Select state");
    stateSelector_->setEnabled(false);
    citySelector_->clear();
    citySelector_->addItem("All cities");
    citySelector_->setEnabled(false);
    display_->setLiveMode(true);
    display_->setSourceLabel("VFD  ·  INTERNET RADIO");
    display_->setTrackInfo("Internet radio",
                           "Choose a country, state, and optional city to browse stations",
                           "LIVE INTERNET STREAM  ·  " + formatEqTag());
    display_->setPlaybackInfo(0, 0, -1, "INTERNET RADIO");
    status_->setText("RADIO BROWSER  ·  LOADING DIRECTORY");
    loadCountries();
}

void MainWindow::openAudioFiles()
{
    const QStringList selected = QFileDialog::getOpenFileNames(
        this, "Open audio or disc image", QDir::homePath(),
        "Audio and disc images (*.wav *.mp3 *.flac *.cue *.bin *.iso);;All files (*)");
    if (selected.isEmpty())
    {
        return;
    }

    const QString cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cacheRoot.isEmpty() || !QDir().mkpath(cacheRoot))
    {
        status_->setText("CANNOT CREATE AUDIO CACHE");
        return;
    }

    QStringList prepared;
    try
    {
        int imageIndex = 0;
        QSet<QString> importedCues;
        for (const QString &path : selected)
        {
            QFileInfo inputInfo(path);
            QString importPath = inputInfo.absoluteFilePath();
            QString extension = inputInfo.suffix().toLower();
            if (extension == "bin")
            {
                const QDir directory = inputInfo.dir();
                const QFileInfoList cueSheets = directory.entryInfoList(
                    QDir::Files | QDir::Readable, QDir::Name);
                const auto matchingCue = std::find_if(
                    cueSheets.cbegin(), cueSheets.cend(), [&inputInfo](const QFileInfo &candidate) {
                        return candidate.suffix().compare("cue", Qt::CaseInsensitive) == 0
                            && candidate.completeBaseName().compare(
                                   inputInfo.completeBaseName(), Qt::CaseInsensitive) == 0;
                    });
                if (matchingCue == cueSheets.cend())
                {
                    status_->setText(QString("NO MATCHING CUE SHEET FOR %1")
                                         .arg(inputInfo.fileName()));
                    return;
                }
                importPath = matchingCue->absoluteFilePath();
                extension = "cue";
            }
            if (extension != "wav" && extension != "mp3" && extension != "flac"
                && extension != "cue" && extension != "iso")
            {
                continue;
            }
            if (extension == "cue")
            {
                const QString cueKey = QDir::cleanPath(importPath);
                if (importedCues.contains(cueKey))
                {
                    continue;
                }
                importedCues.insert(cueKey);
            }
            const QString output = QDir(cacheRoot).filePath(
                QString("import-%1-%2").arg(QCoreApplication::applicationPid()).arg(imageIndex++));
            const std::vector<std::string> tracks = prepareAudio(
                importPath.toStdString(), QFileInfo(importPath).absolutePath().toStdString(),
                output.toStdString());
            for (const std::string &track : tracks)
            {
                prepared.push_back(QString::fromStdString(track));
            }
        }
    }
    catch (const std::exception &error)
    {
        status_->setText(QString("IMPORT FAILED  ·  %1").arg(QString::fromUtf8(error.what())));
        return;
    }
    if (prepared.isEmpty())
    {
        status_->setText("NO SUPPORTED AUDIO FILES SELECTED");
        return;
    }

    audioFiles_ = prepared;
    shuffleQueue_.clear();
    if (shuffleEnabled_)
    {
        for (int index = 0; index < audioFiles_.size(); ++index)
        {
            shuffleQueue_.push_back(index);
        }
        for (int index = shuffleQueue_.size() - 1; index > 0; --index)
        {
            shuffleQueue_.swapItemsAt(index, QRandomGenerator::global()->bounded(index + 1));
        }
    }
    setSourceMode(SourceMode::Local);
    status_->setText(QString("LOCAL LIBRARY  ·  %1 TRACK%2 READY")
                         .arg(audioFiles_.size())
                         .arg(audioFiles_.size() == 1 ? "" : "S"));
}

void MainWindow::playLocalTrack(int index)
{
    if (index < 0 || index >= audioFiles_.size())
    {
        return;
    }
    const QString path = audioFiles_.at(index);
    currentLocalIndex_ = index;
    localDurationMs_ = 0;
    localSeekBaseMs_ = 0;
    lastDisplayedSecond_ = -1;
    shuffleQueue_.removeAll(index);
    playPause_->setText("Ⅱ");
    elapsed_->setText("00:00");
    duration_->setText("00:00");
    positionSlider_->setValue(0);
    positionSlider_->setEnabled(false);
    libraryHeading_->setText("YOUR LIBRARY");
    const QFileInfo info(path);
    display_->setLiveMode(false);
    display_->setSourceLabel("VFD  ·  LOCAL AUDIO");
    display_->setTrackInfo(info.completeBaseName(), "Local audio",
                           QString("%1 AUDIO  ·  %2").arg(info.suffix().toUpper(), formatEqTag()));
    display_->setPlaybackInfo(index + 1, 0, 0, "Playing");
    status_->setText(QString("PLAYING  ·  %1").arg(info.completeBaseName()));
    probeLocalMetadata(path, ++probeGeneration_);
    startPcmPipeline(path, 0, false);
}

void MainWindow::playRadioStation(int index)
{
    if (index < 0 || index >= radioStations_.size())
    {
        return;
    }
    const QJsonObject station = radioStations_.at(index).toObject();
    const QString stream = station.value("url_resolved").toString(
        station.value("url").toString());
    if (stream.isEmpty())
    {
        status_->setText("STATION HAS NO STREAM URL");
        return;
    }
    radioIndex_ = index;
    lastDisplayedSecond_ = -1;
    playPause_->setText("Ⅱ");
    const QString name = station.value("name").toString("Internet radio");
    QStringList details;
    for (const QString &field : {station.value("state").toString(),
                                 station.value("country").toString(),
                                 station.value("tags").toString()})
    {
        const QString value = field.trimmed();
        if (!value.isEmpty())
        {
            details.push_back(value);
        }
    }
    QStringList fmtParts{"LIVE INTERNET STREAM"};
    const QString codec = station.value("codec").toString().trimmed();
    const int bitrate = station.value("bitrate").toInt();
    if (!codec.isEmpty())
    {
        fmtParts.push_back(codec.toUpper());
    }
    if (bitrate > 0)
    {
        fmtParts.push_back(QString("%1 KBPS").arg(bitrate));
    }
    fmtParts.push_back(formatEqTag());

    elapsed_->setText("00:00");
    duration_->setText("LIVE");
    positionSlider_->setValue(0);
    positionSlider_->setEnabled(false);
    display_->setLiveMode(true);
    display_->setSourceLabel("VFD  ·  INTERNET RADIO");
    display_->setTrackInfo(name,
                           details.isEmpty() ? "Internet radio" : details.join("  ·  "),
                           fmtParts.join("  ·  "));
    display_->setPlaybackInfo(index + 1, 0, -1, "CONNECTING");
    status_->setText(QString("CONNECTING  ·  %1").arg(name));
    startPcmPipeline(stream, 0, true);
}

void MainWindow::skipRadio(int direction)
{
    if (radioStations_.isEmpty())
    {
        status_->setText("CHOOSE A COUNTRY AND STATE FIRST");
        return;
    }
    const int count = radioStations_.size();
    int nextIndex = radioIndex_ < 0 ? (direction < 0 ? count - 1 : 0)
                                    : (radioIndex_ + direction + count) % count;
    if (shuffleEnabled_ && direction > 0 && count > 1 && radioIndex_ >= 0)
    {
        int candidate = QRandomGenerator::global()->bounded(count - 1);
        if (candidate >= radioIndex_)
        {
            ++candidate;
        }
        nextIndex = candidate;
    }
    if (nextIndex == playlist_->currentRow())
    {
        playRadioStation(nextIndex);
    }
    else
    {
        playlist_->setCurrentRow(nextIndex);
    }
}

void MainWindow::loadCountries()
{
    radioRetryAction_ = [this] { loadCountries(); };
    radioRetry_->setText("RETRY COUNTRY SEARCH");
    radioRetry_->hide();
    QUrl url("https://de1.api.radio-browser.info/json/countries");
    QUrlQuery query;
    query.addQueryItem("hidebroken", "true");
    query.addQueryItem("order", "stationcount");
    query.addQueryItem("reverse", "true");
    url.setQuery(query);
    sendRadioRequest(url, [this](const QJsonArray &countries) {
        countryIsoCodes_.clear();
        countrySelector_->clear();
        countrySelector_->addItem("Select country");
        for (const QJsonValue &entry : countries)
        {
            const QJsonObject country = entry.toObject();
            const QString name = country.value("name").toString();
            if (!name.isEmpty() && country.value("stationcount").toInt() > 0)
            {
                countrySelector_->addItem(name);
                const QString iso = country.value("iso_3166_1").toString().trimmed().toUpper();
                if (!iso.isEmpty())
                {
                    countryIsoCodes_.insert(name, iso);
                }
            }
        }
        if (countrySelector_->count() == 1)
        {
            radioRetry_->show();
        }
        else
        {
            radioRetryAction_ = {};
        }
        status_->setText(countrySelector_->count() == 1 ? "NO COUNTRIES AVAILABLE"
                                                        : "SELECT A COUNTRY TO BROWSE");
    });
}

void MainWindow::loadStates(const QString &country)
{
    ++cityLookupGeneration_;
    radioRetryAction_ = [this, country] { loadStates(country); };
    radioRetry_->setText("RETRY STATE SEARCH");
    radioRetry_->hide();
    stateSelector_->clear();
    stateSelector_->addItem("Loading states...");
    stateSelector_->setEnabled(false);
    citySelector_->clear();
    citySelector_->addItem("All cities");
    citySelector_->setEnabled(false);
    QUrl url("https://de1.api.radio-browser.info/json/states/"
                 + QString::fromLatin1(QUrl::toPercentEncoding(country)) + "/",
             QUrl::StrictMode);
    QUrlQuery query;
    query.addQueryItem("hidebroken", "true");
    query.addQueryItem("order", "stationcount");
    query.addQueryItem("reverse", "true");
    url.setQuery(query);
    sendRadioRequest(url, [this, country](const QJsonArray &regions) {
        if (sourceMode_ != SourceMode::Radio || countrySelector_->currentText() != country)
        {
            return;
        }
        QStringList states;
        for (const QJsonValue &entry : regions)
        {
            const QJsonObject region = entry.toObject();
            const QString state = region.value("name").toString().trimmed();
            if (!state.isEmpty() && region.value("stationcount").toInt() > 0
                && !states.contains(state, Qt::CaseInsensitive))
            {
                states.push_back(state);
            }
        }
        states.sort(Qt::CaseInsensitive);
        stateSelector_->clear();
        stateSelector_->addItem("Select state");
        stateSelector_->addItems(states);
        stateSelector_->setEnabled(!states.isEmpty());
        if (states.isEmpty())
        {
            radioRetryAction_ = [this, country] { loadStates(country); };
            radioRetry_->setText("RETRY STATE SEARCH");
            radioRetry_->show();
        }
        else
        {
            radioRetryAction_ = {};
            radioRetry_->hide();
        }
        status_->setText(states.isEmpty() ? "NO STATES WITH STATIONS FOUND"
                                          : "SELECT A STATE TO BROWSE STATIONS");
    });
}

void MainWindow::loadCities(const QString &country, const QString &state)
{
    const int requestId = ++cityLookupGeneration_;
    citySelector_->clear();
    citySelector_->addItem("All cities");
    citySelector_->setEnabled(true);

    auto fetchCities = [this, requestId, country, state](const QString &lookupCountry) {
        if (requestId != cityLookupGeneration_ || sourceMode_ != SourceMode::Radio
            || countrySelector_->currentText() != country
            || stateSelector_->currentText() != state)
        {
            return;
        }
        QUrl url("https://countriesnow.space/api/v0.1/countries/state/cities/q");
        QUrlQuery query;
        query.addQueryItem("country", lookupCountry);
        query.addQueryItem("state", state);
        url.setQuery(query);
        QNetworkRequest request(url);
        request.setHeader(QNetworkRequest::UserAgentHeader, "NovaCDPlayer/1.0");
        QNetworkReply *reply = network_->get(request);
        auto *timeout = new QTimer(reply);
        timeout->setSingleShot(true);
        connect(timeout, &QTimer::timeout, reply, &QNetworkReply::abort);
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, timeout, requestId, country, state] {
            timeout->stop();
            const QByteArray payload = reply->readAll();
            const QNetworkReply::NetworkError error = reply->error();
            reply->deleteLater();
            if (requestId != cityLookupGeneration_ || sourceMode_ != SourceMode::Radio
                || countrySelector_->currentText() != country
                || stateSelector_->currentText() != state
                || error != QNetworkReply::NoError)
            {
                return;
            }
            const QJsonObject root = QJsonDocument::fromJson(payload).object();
            if (root.value("error").toBool(true))
            {
                return;
            }
            QStringList cities;
            for (const QJsonValue &value : root.value("data").toArray())
            {
                const QString city = value.toString().trimmed();
                if (!city.isEmpty() && !cities.contains(city, Qt::CaseInsensitive))
                {
                    cities.push_back(city);
                }
            }
            cities.sort(Qt::CaseInsensitive);
            if (!cities.isEmpty())
            {
                citySelector_->clear();
                citySelector_->addItem("All cities");
                citySelector_->addItems(cities);
                citySelector_->setEnabled(true);
            }
        });
        timeout->start(6000);
    };

    const QString iso = countryIsoCodes_.value(country);
    if (!iso.isEmpty() && countriesNowNames_.contains(iso))
    {
        fetchCities(countriesNowNames_.value(iso));
        return;
    }
    if (!iso.isEmpty() && countriesNowNames_.isEmpty())
    {
        QNetworkRequest isoRequest(QUrl("https://countriesnow.space/api/v0.1/countries/iso"));
        isoRequest.setHeader(QNetworkRequest::UserAgentHeader, "NovaCDPlayer/1.0");
        QNetworkReply *isoReply = network_->get(isoRequest);
        auto *timeout = new QTimer(isoReply);
        timeout->setSingleShot(true);
        connect(timeout, &QTimer::timeout, isoReply, &QNetworkReply::abort);
        connect(isoReply, &QNetworkReply::finished, this,
                [this, isoReply, timeout, fetchCities, country, iso] {
            timeout->stop();
            const QByteArray payload = isoReply->readAll();
            const bool ok = isoReply->error() == QNetworkReply::NoError;
            isoReply->deleteLater();
            if (ok)
            {
                const QJsonObject root = QJsonDocument::fromJson(payload).object();
                for (const QJsonValue &entry : root.value("data").toArray())
                {
                    const QJsonObject obj = entry.toObject();
                    const QString code = obj.value("Iso2").toString().trimmed().toUpper();
                    const QString name = obj.value("name").toString().trimmed();
                    if (!code.isEmpty() && !name.isEmpty())
                    {
                        countriesNowNames_.insert(code, name);
                    }
                }
            }
            fetchCities(countriesNowNames_.value(iso, country));
        });
        timeout->start(5000);
        return;
    }
    fetchCities(country);
}

void MainWindow::applyRadioStations(const QJsonArray &stations, const QString &label)
{
    radioStations_ = QJsonArray();
    for (const QJsonValue &entry : stations)
    {
        const QJsonObject station = entry.toObject();
        const QString stream = station.value("url_resolved").toString(
            station.value("url").toString());
        if (stream.startsWith("http://") || stream.startsWith("https://"))
        {
            radioStations_.append(station);
        }
    }
    playlist_->clear();
    for (const QJsonValue &entry : radioStations_)
    {
        const QJsonObject station = entry.toObject();
        const QString name = station.value("name").toString("Unnamed station");
        playlist_->addItem(QString("%1   %2").arg(playlist_->count() + 1, 2, 10,
                                                  QChar('0')).arg(name));
    }
    libraryCount_->setText(QString("%1 STATIONS").arg(radioStations_.size()));
    if (radioStations_.isEmpty())
    {
        radioRetry_->setText("RETRY STATION SEARCH");
        radioRetry_->show();
    }
    else
    {
        radioRetryAction_ = {};
        radioRetry_->hide();
        if (!pcmActive_)
        {
            display_->setTrackInfo("Internet radio", label,
                                   QString("%1 STATIONS AVAILABLE  ·  %2")
                                       .arg(radioStations_.size())
                                       .arg(formatEqTag()));
        }
    }
    status_->setText(radioStations_.isEmpty() ? "NO PLAYABLE STATIONS FOUND"
                                              : QString("%1 STATIONS  ·  USE SKIP TO TUNE")
                                                    .arg(radioStations_.size()));
}

void MainWindow::loadStations(const QString &country, const QString &state, const QString &city)
{
    radioRetryAction_ = [this, country, state, city] { loadStations(country, state, city); };
    radioRetry_->setText("RETRY STATION SEARCH");
    radioRetry_->hide();
    QUrl url("https://de1.api.radio-browser.info/json/stations/search");
    QUrlQuery query;
    query.addQueryItem("country", country);
    query.addQueryItem("countryExact", "true");
    query.addQueryItem("state", state);
    query.addQueryItem("stateExact", "true");
    if (!city.isEmpty())
    {
        query.addQueryItem("name", city);
    }
    query.addQueryItem("hidebroken", "true");
    query.addQueryItem("order", "votes");
    query.addQueryItem("reverse", "true");
    query.addQueryItem("limit", "100");
    url.setQuery(query);
    const QString locationLabel = city.isEmpty()
                                      ? QString("%1, %2").arg(state, country)
                                      : QString("%1, %2, %3").arg(city, state, country);
    status_->setText("SEARCHING STATIONS...");
    sendRadioRequest(url, [this, country, state, city, locationLabel](const QJsonArray &stations) {
        if (sourceMode_ != SourceMode::Radio
            || countrySelector_->currentText() != country
            || stateSelector_->currentText() != state
            || (!city.isEmpty() && citySelector_->currentText() != city))
        {
            return;
        }
        if (stations.isEmpty() && !city.isEmpty())
        {
            QUrl fallback("https://de1.api.radio-browser.info/json/stations/search");
            QUrlQuery fbQuery;
            fbQuery.addQueryItem("country", country);
            fbQuery.addQueryItem("countryExact", "true");
            fbQuery.addQueryItem("name", city);
            fbQuery.addQueryItem("hidebroken", "true");
            fbQuery.addQueryItem("order", "votes");
            fbQuery.addQueryItem("reverse", "true");
            fbQuery.addQueryItem("limit", "100");
            fallback.setQuery(fbQuery);
            sendRadioRequest(fallback, [this, country, state, city, locationLabel](const QJsonArray &fbStations) {
                if (sourceMode_ != SourceMode::Radio
                    || countrySelector_->currentText() != country
                    || stateSelector_->currentText() != state
                    || citySelector_->currentText() != city)
                {
                    return;
                }
                applyRadioStations(fbStations, locationLabel);
            });
            return;
        }
        applyRadioStations(stations, locationLabel);
    });
}

void MainWindow::sendRadioRequest(
    const QUrl &url, const std::function<void(const QJsonArray &)> &callback)
{
    const int requestId = ++radioRequestGeneration_;
    const QStringList hosts{"de1", "nl1", "at1"};
    auto attempt = std::make_shared<std::function<void(int)>>();
    const std::weak_ptr<std::function<void(int)>> weakAttempt = attempt;
    *attempt = [this, url, callback, requestId, hosts, weakAttempt](int hostIndex) {
        if (requestId != radioRequestGeneration_ || sourceMode_ != SourceMode::Radio)
        {
            return;
        }
        QUrl requestUrl = url;
        requestUrl.setHost(hosts.at(hostIndex) + ".api.radio-browser.info");
        QNetworkRequest request(requestUrl);
        request.setHeader(QNetworkRequest::UserAgentHeader, "NovaCDPlayer/1.0");
        QNetworkReply *reply = network_->get(request);
        auto *timeout = new QTimer(reply);
        timeout->setSingleShot(true);
        connect(timeout, &QTimer::timeout, reply, &QNetworkReply::abort);
        const auto continuation = weakAttempt.lock();
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, timeout, callback, requestId, hostIndex, hosts, continuation] {
            timeout->stop();
            const QByteArray payload = reply->readAll();
            const QNetworkReply::NetworkError error = reply->error();
            const QString errorText = reply->errorString();
            const int httpStatus = reply->attribute(
                QNetworkRequest::HttpStatusCodeAttribute).toInt();
            reply->deleteLater();
            if (requestId != radioRequestGeneration_ || sourceMode_ != SourceMode::Radio)
            {
                return;
            }
            if (error != QNetworkReply::NoError || httpStatus < 200 || httpStatus >= 300)
            {
                if (hostIndex + 1 < hosts.size())
                {
                    if (continuation)
                    {
                        (*continuation)(hostIndex + 1);
                    }
                    return;
                }
                status_->setText(QString("RADIO DIRECTORY ERROR  ·  %1")
                                     .arg(error == QNetworkReply::NoError
                                              ? QString("HTTP %1").arg(httpStatus)
                                              : errorText));
                radioRetry_->show();
                return;
            }
            QJsonParseError parseError;
            const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
            if (parseError.error != QJsonParseError::NoError || !document.isArray())
            {
                status_->setText("RADIO DIRECTORY RETURNED INVALID DATA");
                radioRetry_->show();
                return;
            }
            callback(document.array());
        });
        timeout->start(5000);
    };
    (*attempt)(0);
}

void MainWindow::probeLocalMetadata(const QString &path, int generation)
{
    if (probeProcess_)
    {
        probeProcess_->kill();
        probeProcess_->waitForFinished();
        probeProcess_->deleteLater();
        probeProcess_ = nullptr;
    }
    const QString ffprobe = QStandardPaths::findExecutable("ffprobe");
    if (ffprobe.isEmpty())
    {
        return;
    }
    auto *process = new QProcess(this);
    probeProcess_ = process;
    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, process, path, generation](int exitCode, QProcess::ExitStatus) {
        const QByteArray output = process->readAllStandardOutput();
        process->deleteLater();
        if (probeProcess_ == process)
        {
            probeProcess_ = nullptr;
        }
        if (generation != probeGeneration_ || exitCode != 0 || sourceMode_ != SourceMode::Local)
        {
            return;
        }
        const QJsonObject root = QJsonDocument::fromJson(output).object();
        const QJsonObject formatObj = root.value("format").toObject();
        const QJsonObject tags = formatObj.value("tags").toObject();
        auto tagValue = [&tags](const char *lower, const char *upper) {
            const QString a = tags.value(QLatin1String(lower)).toString().trimmed();
            return a.isEmpty() ? tags.value(QLatin1String(upper)).toString().trimmed() : a;
        };

        const QString fallback = QFileInfo(path).completeBaseName();
        const QString title = tagValue("title", "TITLE");
        const QString artist = tagValue("artist", "ARTIST");
        const QString album = tagValue("album", "ALBUM");
        QStringList details;
        if (!artist.isEmpty()) details.push_back(artist);
        if (!album.isEmpty()) details.push_back(album);

        const double durSec = formatObj.value("duration").toString().toDouble();
        if (durSec > 0.0)
        {
            localDurationMs_ = static_cast<qint64>(durSec * 1000.0);
            duration_->setText(formatTime(static_cast<int>(durSec)));
            positionSlider_->setEnabled(true);
            display_->setPlaybackInfo(currentLocalIndex_ + 1,
                                      static_cast<int>(localSeekBaseMs_ / 1000),
                                      static_cast<int>(durSec),
                                      pcmPaused_ ? "Paused" : "Playing");
        }

        QStringList fmtParts{QFileInfo(path).suffix().toUpper() + " AUDIO"};
        const qint64 bitRate = formatObj.value("bit_rate").toString().toLongLong();
        if (bitRate > 0)
        {
            fmtParts.push_back(QString("%1 KBPS").arg(bitRate / 1000));
        }
        for (const QJsonValue &entry : root.value("streams").toArray())
        {
            const QJsonObject stream = entry.toObject();
            if (stream.value("codec_type").toString() == "audio")
            {
                const int sr = stream.value("sample_rate").toString().toInt();
                if (sr > 0)
                {
                    fmtParts.push_back(QString("%1 KHZ").arg(sr / 1000.0, 0, 'f', 1));
                }
                break;
            }
        }
        fmtParts.push_back(formatEqTag());

        display_->setTrackInfo(title.isEmpty() ? fallback : title,
                               details.isEmpty() ? "Local audio" : details.join("  ·  "),
                               fmtParts.join("  ·  "));
    });
    process->start(ffprobe, {"-v", "quiet", "-print_format", "json",
                             "-show_format", "-show_streams", path});
}

void MainWindow::refreshLocalPlaylist()
{
    playlist_->clear();
    for (int index = 0; index < audioFiles_.size(); ++index)
    {
        const QString path = audioFiles_.at(index);
        playlist_->addItem(QString("%1   %2")
                               .arg(index + 1, 2, 10, QChar('0'))
                               .arg(QFileInfo(path).completeBaseName()));
    }
    libraryCount_->setText(QString("%1 TRACKS").arg(audioFiles_.size()));
}

void MainWindow::advanceLocalTrack()
{
    if (shuffleEnabled_)
    {
        if (!shuffleQueue_.isEmpty())
        {
            const int next = shuffleQueue_.takeFirst();
            playlist_->setCurrentRow(next);
        }
        else if (repeatAll_ && !audioFiles_.isEmpty())
        {
            for (int index = 0; index < audioFiles_.size(); ++index)
            {
                if (index != playlist_->currentRow())
                {
                    shuffleQueue_.push_back(index);
                }
            }
            for (int index = shuffleQueue_.size() - 1; index > 0; --index)
            {
                shuffleQueue_.swapItemsAt(index, QRandomGenerator::global()->bounded(index + 1));
            }
            const int next = shuffleQueue_.isEmpty() ? playlist_->currentRow() : shuffleQueue_.takeFirst();
            if (next == playlist_->currentRow()) playLocalTrack(next);
            else playlist_->setCurrentRow(next);
        }
        else
        {
            status_->setText("PLAYBACK COMPLETE");
            playPause_->setText("▶");
            display_->setState("STOPPED");
        }
        return;
    }
    const int current = playlist_->currentRow();
    if (current + 1 < audioFiles_.size())
    {
        playlist_->setCurrentRow(current + 1);
    }
    else if (repeatAll_ && !audioFiles_.isEmpty())
    {
        if (current == 0) playLocalTrack(0);
        else playlist_->setCurrentRow(0);
    }
    else
    {
        status_->setText("PLAYBACK COMPLETE");
        playPause_->setText("▶");
        display_->setState("STOPPED");
    }
}

int MainWindow::nextShuffledIndex(int count, int current)
{
    if (count <= 1)
    {
        return qMax(0, current);
    }
    if (shuffleQueue_.isEmpty())
    {
        for (int index = 0; index < count; ++index)
        {
            if (index != current)
            {
                shuffleQueue_.push_back(index);
            }
        }
        for (int index = shuffleQueue_.size() - 1; index > 0; --index)
        {
            shuffleQueue_.swapItemsAt(index, QRandomGenerator::global()->bounded(index + 1));
        }
    }
    return shuffleQueue_.takeFirst();
}

void MainWindow::chooseEqualizerPreset()
{
    const QStringList presets{"Flat", "Bass Boost", "Warm", "Vocal", "Bright"};
    auto *menu = new QMenu(equalizer_);
    auto *group = new QActionGroup(menu);
    group->setExclusive(true);
    for (const QString &preset : presets)
    {
        QAction *action = menu->addAction(preset);
        action->setCheckable(true);
        action->setChecked(preset == equalizerPreset_);
        group->addAction(action);
        const int presetIndex = presets.indexOf(preset);
        connect(action, &QAction::triggered, this, [this, preset, presetIndex] {
            equalizerPreset_ = preset;
            equalizer_->setText(QString("EQ  ·  %1").arg(preset.toUpper()));
            equalizer_->setStyleSheet(preset == "Flat"
                                          ? QString()
                                          : QString("QPushButton { background: %1; }")
                                                .arg(theme_.value("accent").toString()));
            QSettings().setValue("playback/equalizer", preset);
            player_.setEqualizerPreset(presetIndex);
            if (sourceMode_ == SourceMode::Local && pcmActive_ && currentLocalIndex_ >= 0)
            {
                const qint64 posMs = pcmAudioSink_
                                         ? (localSeekBaseMs_ + pcmAudioSink_->processedUSecs() / 1000)
                                         : localSeekBaseMs_;
                startPcmPipeline(audioFiles_.at(currentLocalIndex_), posMs, false);
                probeLocalMetadata(audioFiles_.at(currentLocalIndex_), ++probeGeneration_);
            }
            else if (sourceMode_ == SourceMode::Radio && pcmActive_ && radioIndex_ >= 0)
            {
                playRadioStation(radioIndex_);
            }
            else
            {
                status_->setText(QString("SOUND PRESET  ·  %1").arg(preset.toUpper()));
            }
        });
    }
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->popup(equalizer_->mapToGlobal(QPoint(0, equalizer_->height())));
}

QString MainWindow::equalizerFilter() const
{
    if (equalizerPreset_ == "Bass Boost")
    {
        return "equalizer=f=100:width_type=q:width=1:g=6,"
               "equalizer=f=250:width_type=q:width=1:g=3";
    }
    if (equalizerPreset_ == "Warm")
    {
        return "equalizer=f=100:width_type=q:width=1:g=3,"
               "equalizer=f=1000:width_type=q:width=1:g=1,"
               "equalizer=f=8000:width_type=q:width=1:g=-2";
    }
    if (equalizerPreset_ == "Vocal")
    {
        return "equalizer=f=120:width_type=q:width=1:g=-1,"
               "equalizer=f=1500:width_type=q:width=1:g=4,"
               "equalizer=f=4000:width_type=q:width=1:g=1";
    }
    if (equalizerPreset_ == "Bright")
    {
        return "equalizer=f=120:width_type=q:width=1:g=-1,"
               "equalizer=f=3000:width_type=q:width=1:g=2,"
               "equalizer=f=8000:width_type=q:width=1:g=4";
    }
    return QString();
}

QString MainWindow::formatEqTag() const
{
    return QString("EQ · %1").arg(equalizerPreset_.toUpper());
}

void MainWindow::startPcmPipeline(const QString &source, qint64 seekMs, bool isLive)
{
    stopPcmPipeline();
    const QAudioDevice device = QMediaDevices::defaultAudioOutput();
    if (device.isNull())
    {
        status_->setText("NO AUDIO OUTPUT DEVICE");
        display_->setState("ERROR");
        return;
    }

    const QAudioFormat format = device.preferredFormat();
    if (!format.isValid() || format.sampleRate() <= 0
        || format.channelCount() <= 0 || format.bytesPerFrame() <= 0)
    {
        status_->setText("AUDIO OUTPUT FORMAT IS INVALID");
        display_->setState("ERROR");
        return;
    }

    QString codec;
    QString rawFormat;
    switch (format.sampleFormat())
    {
    case QAudioFormat::UInt8:
        codec = "pcm_u8";
        rawFormat = "u8";
        break;
    case QAudioFormat::Int16:
        codec = "pcm_s16le";
        rawFormat = "s16le";
        break;
    case QAudioFormat::Int32:
        codec = "pcm_s32le";
        rawFormat = "s32le";
        break;
    case QAudioFormat::Float:
        codec = "pcm_f32le";
        rawFormat = "f32le";
        break;
    default:
        status_->setText("AUDIO OUTPUT FORMAT IS NOT SUPPORTED");
        display_->setState("ERROR");
        return;
    }

    const int gen = ++pipelineGeneration_;
    const qint64 frameBytes = format.bytesPerFrame();
    const qint64 requestedBuffer = qBound<qint64>(
        65536, frameBytes * format.sampleRate(), MaxPcmBufferBytes);
    const int alignedBuffer = static_cast<int>(
        qMax<qint64>(frameBytes, (requestedBuffer / frameBytes) * frameBytes));

    pcmFormat_ = format;
    pcmIsLive_ = isLive;
    pcmActive_ = true;
    pcmPaused_ = false;
    pcmEofHandled_ = false;
    localSeekBaseMs_ = isLive ? 0 : qMax<qint64>(0, seekMs);
    lastDisplayedSecond_ = -1;
    spectrum_.reset();

    PcmRuntimeState &st = pcmStateFor(this);
    st = PcmRuntimeState{};
    st.generation = gen;

    auto *sink = new QAudioSink(device, format, this);
    sink->setBufferSize(alignedBuffer); // ~1s frame-aligned buffer
    sink->setVolume(volumeDial_->value() / 100.0);
    pcmAudioSink_ = sink;
    pcmOutputDevice_ = sink->start();
    if (!pcmOutputDevice_)
    {
        stopPcmPipeline();
        status_->setText("COULD NOT START AUDIO OUTPUT");
        display_->setState("ERROR");
        playPause_->setText("▶");
        return;
    }

    auto *process = new QProcess(this);
    process->setProcessChannelMode(QProcess::SeparateChannels);
    pcmProcess_ = process;
    pcmPending_.clear();

    connect(process, &QProcess::readyReadStandardOutput, this, [this, gen] {
        if (gen == pipelineGeneration_)
        {
            pumpPcmAudio();
        }
    });

    connect(process, &QProcess::readyReadStandardError, this, [this, process, gen] {
        if (gen != pipelineGeneration_ || pcmProcess_ != process)
        {
            return;
        }
        appendCappedStderr(pcmStateFor(this).stderrTail, process->readAllStandardError());
    });

    connect(sink, &QAudioSink::stateChanged, this, [this, sink, gen](QAudio::State state) {
        if (gen != pipelineGeneration_ || pcmAudioSink_ != sink)
        {
            return;
        }
        if (sink->error() != QAudio::NoError && sink->error() != QAudio::UnderrunError)
        {
            status_->setText("AUDIO OUTPUT FAILED");
            display_->setState("ERROR");
            playPause_->setText("▶");
            stopPcmPipeline();
            return;
        }
        if (state == QAudio::ActiveState && !pcmPaused_)
        {
            const QString activeState = pcmIsLive_ ? "ON AIR" : "Playing";
            status_->setText(activeState.toUpper());
            display_->setState(activeState);
        }
        else if ((state == QAudio::IdleState || sink->error() == QAudio::UnderrunError)
                 && !pcmPaused_)
        {
            pumpPcmAudio();
        }
    });

    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, process, gen](int exitCode, QProcess::ExitStatus exitStatus) {
        if (gen != pipelineGeneration_ || pcmProcess_ != process)
        {
            process->deleteLater();
            return;
        }
        PcmRuntimeState &state = pcmStateFor(this);
        appendCappedStderr(state.stderrTail, process->readAllStandardError());
        const QString error = QString::fromUtf8(state.stderrTail).trimmed();

        const bool failed = (exitCode != 0) || (exitStatus != QProcess::NormalExit);
        if (failed)
        {
            const bool wasLive = pcmIsLive_;
            stopPcmPipeline();
            status_->setText(error.isEmpty()
                                 ? (wasLive ? "RADIO STREAM FAILED" : "PLAYBACK FAILED")
                                 : error);
            display_->setState("ERROR");
            playPause_->setText("▶");
            return;
        }

        // Keep pcmProcess_ alive so pumpPcmAudio() drains QProcess's chunked stdout
        // in bounded, frame-aligned writes without copying the whole track into pcmPending_.
        state.processFinished = true;
        pcmEofHandled_ = false;
        pumpPcmAudio();
    });

    connect(process, &QProcess::errorOccurred, this,
            [this, process, gen](QProcess::ProcessError error) {
        if (gen != pipelineGeneration_ || pcmProcess_ != process)
        {
            return;
        }
        if (error == QProcess::FailedToStart)
        {
            const QString msg = process->errorString();
            stopPcmPipeline();
            status_->setText(msg);
            display_->setState("ERROR");
            playPause_->setText("▶");
        }
    });

    QStringList args{"-hide_banner", "-loglevel", "error", "-nostdin"};
    if (!isLive && seekMs > 0)
    {
        args << "-ss" << QString::number(seekMs / 1000.0, 'f', 3);
    }
    args << "-i" << source << "-vn";
    const QString filter = equalizerFilter();
    if (!filter.isEmpty())
    {
        args << "-af" << filter;
    }
    args << "-ac" << QString::number(format.channelCount())
         << "-ar" << QString::number(format.sampleRate())
         << "-acodec" << codec
         << "-f" << rawFormat
         << "pipe:1";

    process->setProgram(QString::fromUtf8(FFMPEG_EXECUTABLE));
    process->setArguments(args);
    process->start();
}

void MainWindow::stopPcmPipeline()
{
    ++pipelineGeneration_;
    QAudioSink *sink = pcmAudioSink_;
    QProcess *process = pcmProcess_;
    pcmAudioSink_ = nullptr;
    pcmOutputDevice_ = nullptr;
    pcmProcess_ = nullptr;
    pcmActive_ = false;
    pcmPaused_ = false;
    pcmEofHandled_ = false;
    pcmPending_.clear();
    pcmStates().remove(this);
    if (sink)
    {
        sink->disconnect(this);
        sink->stop();
        sink->deleteLater();
    }
    if (process)
    {
        process->disconnect(this);
        if (process->state() != QProcess::NotRunning)
        {
            process->kill();
            process->waitForFinished(1000);
        }
        process->deleteLater();
    }
}

void MainWindow::pumpPcmAudio()
{
    if (!pcmAudioSink_ || !pcmOutputDevice_ || pcmPaused_)
    {
        return;
    }

    PcmRuntimeState &st = pcmStateFor(this);
    if (st.generation != pipelineGeneration_ || st.inPump)
    {
        return;
    }
    const int pumpGen = st.generation;
    st.inPump = true;
    struct PumpGuard
    {
        const QObject *owner;
        int gen;
        ~PumpGuard()
        {
            auto it = pcmStates().find(owner);
            if (it != pcmStates().end() && it->generation == gen)
            {
                it->inPump = false;
            }
        }
    } guard{this, pumpGen};

    const int frameBytes = qMax(1, pcmFormat_.bytesPerFrame());
    const int sampleRate = pcmFormat_.sampleRate();
    const qint64 bytesPerSecond = static_cast<qint64>(frameBytes) * qMax(1, sampleRate);
    const qint64 sinkBuffer = pcmAudioSink_->bufferSize();
    const qint64 initialFree = pcmAudioSink_->bytesFree();

    // Never write more than bytesFree() (and cap per-pump budget to sinkBuffer so
    // backends that update bytesFree() asynchronously cannot be overrun in one call).
    qint64 remainingBudget = sinkBuffer > 0 ? qMin(initialFree, sinkBuffer) : initialFree;

    while (remainingBudget >= frameBytes)
    {
        const qint64 liveFree = pcmAudioSink_->bytesFree();
        const qint64 allowedFree = qMin(remainingBudget, liveFree);
        if (allowedFree < frameBytes)
        {
            break;
        }

        qsizetype pendingAvail = pcmPending_.size() - st.pendingOffset;
        if (pendingAvail < frameBytes)
        {
            if (!pcmProcess_)
            {
                if (pendingAvail > 0)
                {
                    pcmPending_.clear();
                    st.pendingOffset = 0;
                }
                break;
            }

            const qint64 procAvail = pcmProcess_->bytesAvailable();
            if (pendingAvail + procAvail < frameBytes)
            {
                if (st.processFinished)
                {
                    // Discard any incomplete trailing partial frame (< 1 frame) on true EOF.
                    pcmPending_.clear();
                    st.pendingOffset = 0;
                    pcmProcess_->disconnect(this);
                    pcmProcess_->deleteLater();
                    pcmProcess_ = nullptr;
                }
                break;
            }

            // Compact any tiny leftover bytes (< frameBytes) before appending.
            if (st.pendingOffset > 0)
            {
                if (pendingAvail > 0)
                {
                    pcmPending_ = pcmPending_.mid(st.pendingOffset);
                }
                else
                {
                    pcmPending_.clear();
                }
                st.pendingOffset = 0;
            }

            const qint64 room = qMax<qint64>(0, MaxPcmWriteChunkBytes - pendingAvail);
            const qint64 maxFetch = qMin(qMin(allowedFree, room), procAvail);
            const qint64 toRead = ((pendingAvail + maxFetch) / frameBytes) * frameBytes - pendingAvail;
            if (toRead <= 0)
            {
                break;
            }

            const QByteArray chunk = pcmProcess_->read(toRead);
            if (chunk.isEmpty())
            {
                break;
            }
            pcmPending_.append(chunk);
            pendingAvail = pcmPending_.size() - st.pendingOffset;
            if (pendingAvail < frameBytes)
            {
                break;
            }
        }

        const qint64 writeLimit = qMin(qMin<qint64>(allowedFree, pendingAvail), MaxPcmWriteChunkBytes);
        const qint64 alignedSize = (writeLimit / frameBytes) * frameBytes;
        if (alignedSize <= 0)
        {
            break;
        }

        const char *dataPtr = pcmPending_.constData() + st.pendingOffset;
        const qint64 written = pcmOutputDevice_->write(dataPtr, alignedSize);
        if (written <= 0)
        {
            break;
        }

        const qint64 specBytes = (written / frameBytes) * frameBytes;
        if (specBytes > 0)
        {
            SpectrumAnalyzer::SampleFormat fmt = SpectrumAnalyzer::SampleFormat::Int16;
            switch (pcmFormat_.sampleFormat())
            {
            case QAudioFormat::UInt8: fmt = SpectrumAnalyzer::SampleFormat::UInt8; break;
            case QAudioFormat::Int16: fmt = SpectrumAnalyzer::SampleFormat::Int16; break;
            case QAudioFormat::Int32: fmt = SpectrumAnalyzer::SampleFormat::Int32; break;
            case QAudioFormat::Float: fmt = SpectrumAnalyzer::SampleFormat::Float; break;
            default: break;
            }
            spectrum_.pushPcm(dataPtr, static_cast<int>(specBytes),
                              pcmFormat_.channelCount(), sampleRate, fmt);
        }

        st.pendingOffset += written;
        st.totalBytesWritten += written;
        remainingBudget -= written;

        if (st.pendingOffset >= pcmPending_.size())
        {
            pcmPending_.clear();
            st.pendingOffset = 0;
        }

        if (pcmProcess_ && st.processFinished
            && pcmProcess_->bytesAvailable() == 0 && pcmPending_.isEmpty())
        {
            pcmProcess_->disconnect(this);
            pcmProcess_->deleteLater();
            pcmProcess_ = nullptr;
        }
    }

    // Release FFmpeg once finished if nothing remains buffered (even if sink was full above).
    if (pcmProcess_ && st.processFinished
        && pcmProcess_->bytesAvailable() == 0 && pcmPending_.isEmpty())
    {
        pcmProcess_->disconnect(this);
        pcmProcess_->deleteLater();
        pcmProcess_ = nullptr;
    }

    // Only check for EOF once FFmpeg has exited cleanly AND every buffered byte was written.
    if (!pcmProcess_ && st.processFinished && pcmPending_.isEmpty() && !pcmEofHandled_)
    {
        if (st.totalBytesWritten <= 0 && !pcmIsLive_)
        {
            pcmEofHandled_ = true;
            stopPcmPipeline();
            status_->setText("NO AUDIO DATA DECODED");
            display_->setState("ERROR");
            playPause_->setText("▶");
            return;
        }

        const qint64 playedUSecs = pcmAudioSink_->processedUSecs();
        const qint64 totalWrittenUSecs = bytesPerSecond > 0
            ? (static_cast<qint64>(st.totalBytesWritten / bytesPerSecond) * 1000000LL
               + (st.totalBytesWritten % bytesPerSecond) * 1000000LL / bytesPerSecond)
            : 0;
        const bool sinkIdle = pcmAudioSink_->state() == QAudio::IdleState;
        const bool bufferEmpty = sinkBuffer <= 0
                              || (pcmAudioSink_->bytesFree() + frameBytes) >= sinkBuffer;
        const bool audioPlayedOut = totalWrittenUSecs <= 0
                                 || (playedUSecs + EofPlayedToleranceUSecs) >= totalWrittenUSecs;

        bool readyToAdvance = false;
        if (sinkIdle && bufferEmpty)
        {
            if (audioPlayedOut)
            {
                readyToAdvance = true;
            }
            else if (playedUSecs != st.lastProcessedUSecs || !st.idleTimer.isValid())
            {
                st.lastProcessedUSecs = playedUSecs;
                st.idleTimer.start();
            }
            else if (st.idleTimer.elapsed() >= EofIdleFallbackMs)
            {
                readyToAdvance = true;
            }
        }
        else
        {
            st.lastProcessedUSecs = playedUSecs;
            st.idleTimer.invalidate();
        }

        if (readyToAdvance)
        {
            pcmEofHandled_ = true;
            const bool wasLive = pcmIsLive_;
            const int gen = pipelineGeneration_;
            QTimer::singleShot(150, this, [this, gen, wasLive] {
                if (gen != pipelineGeneration_)
                {
                    return;
                }
                if (pcmAudioSink_ && (pcmPaused_ || pcmAudioSink_->state() != QAudio::IdleState))
                {
                    pcmEofHandled_ = false;
                    return;
                }
                stopPcmPipeline();
                if (wasLive && sourceMode_ == SourceMode::Radio)
                {
                    skipRadio(1);
                }
                else if (!wasLive && sourceMode_ == SourceMode::Local)
                {
                    advanceLocalTrack();
                }
            });
        }
    }
}
