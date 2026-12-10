#include "TAtherizMap.h"

#include <QFontDatabase>
#include <QFontInfo>
#include <QFontMetrics>
#include <QImage>
#include <QJsonArray>
#include <QtTest>

#ifndef ATHERIZ_STANDALONE_TEST
#include "GroupedTest.h"
#include "ProfileSessionTestHelper.h"
#include "TCommandLine.h"
#include "TMainConsole.h"
#include <QSplitter>
#endif

class AtherizMapTerminalTest : public QObject
{
    Q_OBJECT

private slots:
#ifndef ATHERIZ_STANDALONE_TEST
    void telnetCompletionUsesServerVerbsOnlyAtTheStartOfTheLine()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }
        TestProfile::Session profile;
        QVERIFY2(profile.start(qsl("Atheriz-completion-test")), qPrintable(profile.why()));
        auto* host = profile.host();
        auto* server = profile.server();
        TCommandLine* line = host->mainConsoleView()->mpCommandLine;
        QVERIFY(line);
        host->mEnableGMCP = true;
        server->sendRaw(QByteArray::fromHex("fffbc9"));
        QTRY_VERIFY(server->receivedSoFar().contains("Atheriz.Commands 1"));

        const auto sendList = [server](const QByteArray& names) {
            server->sendRaw(QByteArray::fromHex("fffac9") + "Atheriz.Commands.List " + names + QByteArray::fromHex("fff0"));
        };
        const auto complete = [line](const QString& text) {
            QTest::keyClick(line, Qt::Key_Escape);
            line->setPlainText(text);
            line->moveCursor(QTextCursor::End);
            QTest::keyClick(line, Qt::Key_Tab);
            return line->toPlainText();
        };

        mudlet::self()->show();
        line->setFocus();
        QTest::keyClicks(line, "zzv");
        const auto previewPixels = [line] {
            const auto caret = line->cursorRect();
            const QRect suffix(caret.right() + 2, caret.top(), 60, caret.height());
            return line->viewport()->grab(suffix).toImage();
        };
        const auto blank = previewPixels();
        sendList(R"(["zzverbfirst","zzverbsecond","bad word"])");
        QTRY_COMPARE(host->mTelnet.commandCompletions(), QStringList({qsl("zzverbfirst"), qsl("zzverbsecond")}));
        QTRY_VERIFY(previewPixels() != blank);
        QCOMPARE(line->toPlainText(), qsl("zzv"));
        line->selectAll();
        QTest::keyClick(line, Qt::Key_Right);
        QCOMPARE(line->toPlainText(), qsl("zzv"));
        QTest::keyClick(line, Qt::Key_Left);
        QTest::keyClick(line, Qt::Key_Right);
        QCOMPARE(line->toPlainText(), qsl("zzv"));
        QTest::keyClick(line, Qt::Key_Right);
        QCOMPARE(line->toPlainText(), qsl("zzverbfirst"));
        QCOMPARE(complete(qsl("  ZZVERB")), qsl("  zzverbfirst"));
        QTest::keyClick(line, Qt::Key_Tab);
        QCOMPARE(line->toPlainText(), qsl("  zzverbsecond"));
        QCOMPARE(complete(qsl("say zzverb")), qsl("say zzverb"));
        QVERIFY(host->mLuaInterpreter.compileAndExecuteScript(qsl("addCmdLineSuggestion('main', 'zzverbpackage')")));
        QCOMPARE(complete(qsl("say zzverb")), qsl("say zzverbpackage"));
        QVERIFY(!server->receivedSoFar().contains("zzverb"));

        sendList(R"(["zzverbnew"])");
        QTRY_COMPARE(host->mTelnet.commandCompletions(), QStringList({qsl("zzverbnew")}));
        QCOMPARE(complete(qsl("zzverb")), qsl("zzverbnew"));
        line->clear();
        QTest::keyClicks(line, "zzv");
        QTRY_VERIFY(previewPixels() != blank);
        QTest::keyClick(line, Qt::Key_Return);
        QTRY_VERIFY(server->receivedSoFar().contains("zzv\r\n"));
        QVERIFY(!server->receivedSoFar().contains("zzverbnew"));
        server->sendRaw(QByteArray::fromHex("fffcc9"));
        QTRY_VERIFY(host->mTelnet.commandCompletions().isEmpty());
        QCOMPARE(complete(qsl("zzverb")), qsl("zzverbpackage"));
    }

    void telnetServerChoosesWhichCommandsStayOutOfTranscriptAndHistory()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }
        TestProfile::Session profile;
        QVERIFY2(profile.start(qsl("Atheriz-echo-test")), qPrintable(profile.why()));
        auto* host = profile.host();
        auto* server = profile.server();
        auto* console = host->mainConsoleView();
        TCommandLine* line = console->mpCommandLine;
        QVERIFY(line);
        host->mCommandEchoMode = Host::CommandEchoMode::Always;
        host->mAutoClearCommandLineAfterSend = false;
        host->mEnableGMCP = true;

        server->sendRaw(QByteArray::fromHex("fffbc9"));
        QTRY_VERIFY(server->receivedSoFar().contains("Atheriz.CommandEcho 1"));
        const auto sendPolicy = [server](const QByteArray& names) {
            server->sendRaw(QByteArray::fromHex("fffac9") + "Atheriz.CommandEcho.Hide " + names + QByteArray::fromHex("fff0"));
        };
        const auto submit = [line](const QString& command) {
            line->setPlainText(command);
            QTest::keyClick(line, Qt::Key_Return);
        };

        submit(qsl("connect visible-before-policy"));
        QTRY_VERIFY(server->receivedSoFar().contains("connect visible-before-policy"));
        QVERIFY(console->buffer.lineBuffer.join(u'\n').contains(qsl("connect visible-before-policy")));

        sendPolicy(R"(["connect","secretverb"])");
        QTRY_VERIFY(host->mTelnet.hasHiddenEchoCommands());
        const QString connect = qsl("CONNECT fake-account test-credential");
        line->setPlainText(connect);
        QCOMPARE(line->toPlainText(), connect);
        QTest::keyClick(line, Qt::Key_Return);
        QTRY_VERIFY(server->receivedSoFar().contains(connect.toUtf8()));
        QVERIFY(!console->buffer.lineBuffer.join(u'\n').contains(qsl("test-credential")));
        QVERIFY(line->toPlainText().isEmpty());
#if defined(Q_OS_MACOS)
        QTest::keyClick(line, Qt::Key_Up, Qt::KeypadModifier);
#else
        QTest::keyClick(line, Qt::Key_Up);
#endif
        QCOMPARE(line->toPlainText(), qsl("connect visible-before-policy"));

        submit(qsl("secretverb other-credential"));
        QTRY_VERIFY(server->receivedSoFar().contains("secretverb other-credential"));
        QVERIFY(!console->buffer.lineBuffer.join(u'\n').contains(qsl("other-credential")));
        submit(qsl("help echo-policy-test"));
        QTRY_VERIFY(server->receivedSoFar().contains("help echo-policy-test"));
        QVERIFY(console->buffer.lineBuffer.join(u'\n').contains(qsl("help echo-policy-test")));

        sendPolicy("[]");
        QTRY_VERIFY(!host->mTelnet.hasHiddenEchoCommands());
        submit(qsl("connect visible-after-clearing"));
        QTRY_VERIFY(server->receivedSoFar().contains("connect visible-after-clearing"));
        QVERIFY(console->buffer.lineBuffer.join(u'\n').contains(qsl("connect visible-after-clearing")));
    }

    void telnetNegotiationShowsPaneAndDraggingResizesBothTerminals()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }
        TestProfile::Session profile;
        QVERIFY2(profile.start(qsl("Atheriz-map-test")), qPrintable(profile.why()));
        auto* host = profile.host();
        auto* server = profile.server();
        mudlet::self()->resize(1200, 800);
        mudlet::self()->show();
        const auto findSplit = [host] {
            return host->mainConsoleView()->findChild<QSplitter*>(qsl("atherizTerminalSplitter"));
        };
        QVERIFY(!findSplit());

        host->mEnableGMCP = true;
        server->sendRaw(QByteArray::fromHex("fffbc9"));
        QTRY_VERIFY(server->receivedSoFar().contains("Atheriz.Map 1"));
        const QByteArray enable = QByteArray::fromHex("fffac9") + "Atheriz.Map.Enable {}" + QByteArray::fromHex("fff0");
        server->sendRaw(enable.left(8));
        QVERIFY(!findSplit());
        server->sendRaw(enable.mid(8));
        QTRY_VERIFY(findSplit());
        auto* split = findSplit();
        auto* right = split->widget(1);
        QTRY_VERIFY(right->isVisible());
        QTRY_VERIFY(server->receivedSoFar().contains("Atheriz.Map.Size"));
        const QByteArray frame = QByteArray::fromHex("fffac9") + "Atheriz.Map.Frame {\"map\":\"O\",\"symbol\":\"+\",\"pos\":[0,0],\"show_legend\":false}" + QByteArray::fromHex("fff0");
        QSignalSpy mapMessages(&host->mTelnet, &cTelnet::signal_atherizMap);
        server->sendRaw(frame.left(frame.size() - 3));
        QCoreApplication::processEvents();
        QCOMPARE(mapMessages.size(), 0);
        server->sendRaw(frame.right(3));
        QTRY_COMPARE(mapMessages.size(), 1);
        QVERIFY(host->mLuaInterpreter.compileAndExecuteScript(qsl("assert(gmcp.Atheriz.Map.Frame.map == 'O')")));
        bool painted = false;
        const auto image = right->grab().toImage();
        for (int y = 0; y < image.height() && !painted; ++y) {
            for (int x = 0; x < image.width(); ++x) {
                painted |= image.pixelColor(x, y).value() > 100;
            }
        }
        QVERIFY(painted);
        QTRY_VERIFY(split->sizes().first() > 150);
        QTRY_VERIFY(split->sizes().last() > 150);
        const auto initial = split->sizes();

        auto* handle = split->handle(1);
        const QPoint middle = handle->rect().center();
        QTest::mousePress(handle, Qt::LeftButton, Qt::NoModifier, middle);
        QTest::mouseMove(handle, middle + QPoint(70, 0));
        QTRY_VERIFY(split->sizes().first() > initial.first());
        QVERIFY(split->sizes().last() < initial.last());
        QTest::mouseRelease(handle, Qt::LeftButton, Qt::NoModifier, handle->rect().center());
        const auto moved = split->sizes();
        server->sendRaw(QByteArray::fromHex("fffac9") + "Atheriz.Map.Disable {}" + QByteArray::fromHex("fff0"));
        QTRY_VERIFY(right->isHidden());
        server->sendRaw(enable);
        QTRY_COMPARE(split->sizes(), moved);
    }
#endif

    void glyphsJoinAtCellBoundaries()
    {
        for (const auto& family : {QStringLiteral("Kreative Square"), QStringLiteral("DejaVu Sans Mono")}) {
            TAtherizMap map(nullptr);
            const bool square = family == QStringLiteral("Kreative Square");
            if (!square && !QFontDatabase::families().contains(family))
                continue;
            if (!square) {
                QFont selected = map.font();
                selected.setFamily(family);
                map.setFont(selected);
            }
            QCOMPARE(QFontInfo(map.font()).family(), family);
            const QFontMetrics metrics(map.font());
            map.resize(metrics.horizontalAdvance(u'M') * 3, metrics.height() * 3);
            map.receive(QStringLiteral("Enable"), {});

            QString glyphs = QStringLiteral("═║█");
            if (square)
                glyphs += QStringLiteral("\uF201⬛");
            for (const QChar glyph : std::as_const(glyphs)) {
                const QString row(3, glyph);
                map.receive(QStringLiteral("Frame"), {{QStringLiteral("map"), row + u'\n' + row + u'\n' + row}, {QStringLiteral("show_legend"), false}});
                const QImage image = map.grab().toImage();
                QVERIFY(!image.isNull());
                const bool vertical = glyph == u'║';
                const int along = vertical ? image.height() : image.width();
                const int across = vertical ? image.width() : image.height();
                const auto pixel = [&](int offset, int band) {
                    return (vertical ? image.pixelColor(band, offset) : image.pixelColor(offset, band)).red();
                };
                int brightest = 0;
                for (int band = 1; band < across - 1; ++band) {
                    const int expected = (glyph == u'█' || glyph == u'⬛') ? 255 : pixel(along / 2, band);
                    brightest = qMax(brightest, expected);
                    for (int offset = 1; offset < along - 1; ++offset) {
                        QVERIFY2(qAbs(pixel(offset, band) - expected) <= 2, qPrintable(QStringLiteral("U+%1 at offset %2, band %3").arg(int(glyph.unicode()), 4, 16, u'0').arg(offset).arg(band)));
                    }
                }
                QVERIFY(brightest > 128);
            }

            map.receive(QStringLiteral("Frame"), {{QStringLiteral("map"), QStringLiteral("║║║\n║║║\n║║║")}, {QStringLiteral("show_legend"), false}});
            const auto normal = map.grab().toImage();
            map.receive(QStringLiteral("Frame"), {{QStringLiteral("map"), QStringLiteral("\x1b[1m║║║\n║║║\n║║║")}, {QStringLiteral("show_legend"), false}});
            const auto bold = map.grab().toImage();
            if (square)
                QVERIFY(normal != bold);
            for (int y = 1; y < bold.height() - 1; ++y) {
                for (int x = 1; x < bold.width() - 1; ++x)
                    QVERIFY(qAbs(bold.pixelColor(x, y).red() - bold.pixelColor(x, bold.height() / 2).red()) <= 2);
            }
        }
    }

    void replacesAndClearsOverlayOnColoredTerrain()
    {
        TAtherizMap map(nullptr);
        QCOMPARE(QFontInfo(map.font()).family(), QStringLiteral("Kreative Square"));
        const QFontMetrics metrics(map.font());
        map.resize(metrics.horizontalAdvance(u'M') * 5, metrics.height() * 3);
        map.receive(QStringLiteral("Enable"), {});
        const QString base = QStringLiteral("\x1b[38;2;0;0;255;48;2;20;30;40mO");
        QJsonObject frame{{QStringLiteral("show_legend"), false}, {QStringLiteral("map"), base}};
        map.receive(QStringLiteral("Frame"), frame);
        const QImage original = map.grab().toImage();
        QVERIFY(!original.isNull());

        frame[QStringLiteral("map")] = QStringLiteral("\x1b[>43;255;0;0+z") + base;
        map.receive(QStringLiteral("Frame"), frame);
        const auto withPlus = map.grab().toImage();
        bool red = false;
        bool blue = false;
        bool unchangedBackground = false;
        for (int y = 0; y < withPlus.height(); ++y) {
            for (int x = 0; x < withPlus.width(); ++x) {
                const QColor ink = withPlus.pixelColor(x, y);
                red |= ink.red() > 120 && ink.red() > ink.blue();
                blue |= ink.blue() > 120 && ink.blue() > ink.red();
                unchangedBackground |= ink == QColor(20, 30, 40) && ink == original.pixelColor(x, y);
            }
        }
        QVERIFY(red);
        QVERIFY(blue);
        QVERIFY(unchangedBackground);
        QVERIFY(withPlus != original);

        frame[QStringLiteral("map")] = base;
        map.receive(QStringLiteral("Frame"), frame);
        QCOMPARE(map.grab().toImage(), original);
    }

    void legendColorsMatchExplicitForegrounds()
    {
        TAtherizMap map(nullptr);
        map.resize(600, 320);
        map.receive(QStringLiteral("Enable"), {});
        const auto entry = [](const QString& symbol, const QString& description) {
            return QJsonArray{symbol, description, QJsonArray{0, 0}};
        };
        const auto render = [&](std::initializer_list<QJsonArray> entries) {
            QJsonArray legend;
            for (const auto& item : entries)
                legend.append(item);
            map.receive(QStringLiteral("Frame"), {{QStringLiteral("map"), QStringLiteral(".")}, {QStringLiteral("legend"), legend}});
            return map.grab().toImage();
        };
        const auto name = QStringLiteral("a");
        const auto plain = render({entry(QStringLiteral("@"), name)});
        QVERIFY(plain == render({entry(QStringLiteral("\x1b[49m@"), name)}));
        QVERIFY(plain == render({entry(QStringLiteral("\x1b[31;39m@"), name)}));
        const auto grouped = render({entry(QStringLiteral("@"), name), entry(QStringLiteral("\x1b[31m+"), QStringLiteral("b")), entry(QStringLiteral("\x1b[32mX"), QStringLiteral("c"))});
        QVERIFY(grouped == render({entry(QStringLiteral("\x1b[48;2;128;0;0;38;2;0;128;0m@"), QStringLiteral("a, b, c"))}));
        QVERIFY(render({entry(QStringLiteral("@\u0301"), name)}) == render({entry(QStringLiteral("?"), name)}));
    }

    void highlightBeforeFramePersistsWhenPlayerMoves()
    {
        TAtherizMap map(nullptr);
        const QFontMetrics metrics(map.font());
        const QSize cell(metrics.horizontalAdvance(u'M'), metrics.height());
        map.resize(cell.width() * 20, cell.height() * 6);
        map.receive(QStringLiteral("Enable"), {});
        map.receive(QStringLiteral("Background"),
                    {{QStringLiteral("background"), QJsonObject{{QStringLiteral("color"), QJsonArray{1, 2, 3}}, {QStringLiteral("coords"), QJsonArray{QJsonArray{11, 20}}}}}});
        map.receive(QStringLiteral("Frame"),
                    {{QStringLiteral("map"), QStringLiteral("\x1b[38;2;25;50;75mabc\x1b[0m\ndef")},
                     {QStringLiteral("min_x"), 10},
                     {QStringLiteral("max_y"), 20},
                     {QStringLiteral("pos"), QJsonArray{1, 0}},
                     {QStringLiteral("symbol"), QStringLiteral("\x1b[38;2;100;101;102m@\x1b[0m")},
                     {QStringLiteral("show_legend"), false}});

        const auto first = map.grab().toImage();
        const QRect oldCell(9 * cell.width(), 2 * cell.height(), cell.width(), cell.height());
        const QRect newCell(8 * cell.width(), 3 * cell.height(), cell.width(), cell.height());
        const auto region = [&first](QRect rect) {
            const qreal scale = first.devicePixelRatio();
            return QRect(rect.topLeft() * scale, rect.size() * scale);
        };
        QCOMPARE(first.pixelColor(region(oldCell).topLeft()), QColor(1, 2, 3));
        map.receive(QStringLiteral("Position"), {{QStringLiteral("pos"), QJsonArray{0, 1}}});
        const auto moved = map.grab().toImage();
        QCOMPARE(moved.pixelColor(region(oldCell).topLeft()), QColor(1, 2, 3));
        QVERIFY(first.copy(region(oldCell)) != moved.copy(region(oldCell)));
        QVERIFY(first.copy(region(newCell)) != moved.copy(region(newCell)));
    }

    void readerModeRetainsServerVisibilityAndGridSize()
    {
        TAtherizMap map(nullptr);
        const QFontMetrics metrics(map.font());
        map.resize(metrics.horizontalAdvance(u'M') * 20, metrics.height() * 6);
        map.hide();
        QList<QSize> sizes;
        map.sizeChanged = [&sizes](QSize size) {
            sizes.append(size);
        };
        map.setReaderMode(true);
        map.receive(QStringLiteral("Enable"), {});
        QVERIFY(map.isHidden());
        QVERIFY(sizes.isEmpty());
        map.setReaderMode(false);
        QTRY_COMPARE(sizes.size(), 1);
        QCOMPARE(sizes.first(), QSize(20, 5));
        map.receive(QStringLiteral("GetSize"), {});
        QCOMPARE(sizes.size(), 2);
        map.receive(QStringLiteral("Disable"), {});
        QVERIFY(map.isHidden());
    }
};

#include "AtherizMapTerminalTest.moc"
#ifdef ATHERIZ_STANDALONE_TEST
QTEST_MAIN(AtherizMapTerminalTest)
#else
MUDLET_GROUPED_TEST_MAIN(AtherizMapTerminalTest)
#endif
