#pragma once
struct ChompChecks {
    static int run(ACS_Wynn_Builder &window) {
        auto *overlay = window.findChild<TechChomp *>();
        CHECK(overlay && !overlay->running() && !overlay->isVisible());
        auto &fx = *overlay;
        CHECK(fx.testAttribute(Qt::WA_TransparentForMouseEvents) && fx.focusPolicy() == Qt::NoFocus);
        CHECK(fx.heads.size() == QSize(1536, 192) && fx.suit.size() == QSize(1920, 720));
        window.resize(1069, 656);
        window.activateWindow();
        QApplication::processEvents();
        auto *area = fx.parentWidget();
        auto *field = window.findChild<QLineEdit *>("entry_essid");
        auto *hidden = window.findChild<QLineEdit *>("entry_ssh_pass");
        auto *deploy = window.findChild<QPushButton *>("btn_deploy");
        auto *toggle = window.findChild<QCheckBox *>("chk_wynn_legacy");
        CHECK(field && hidden && deploy && toggle);
        fx.setMode(TechChomp::Cable);
        CHECK(!fx.eligible(hidden) && !fx.eligible(deploy) && fx.eligible(field));
        auto click = [](QWidget *target, QPoint local) {
            for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                QMouseEvent e(type, QPointF(local), QPointF(target->mapToGlobal(local)), Qt::LeftButton,
                              type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                              Qt::NoModifier);
                QApplication::sendEvent(target, &e);
            }
        };
        click(field, {9, 12});
        click(hidden, {8, 10});
        click(field, {11, 12});
        CHECK(fx.count == 2 && !fx.running());
        click(field, {10, 12});
        CHECK(fx.running() && fx.count == 0 && field->isEnabled());
        const QPoint here = field->mapToGlobal(field->rect().center());
        CHECK(area->childAt(area->mapFromGlobal(here)) == field);
        const auto prior = field->cursor().shape();
        fx.advance(2.05, here);
        CHECK(fx.running() && field->cursor().shape() == Qt::BlankCursor);
        fx.advance(2.08, here + QPoint(12, 0));
        CHECK(field->cursor().shape() == prior);
        fx.advance(2.11, here);
        CHECK(field->cursor().shape() == Qt::BlankCursor);
        {
            QDialog dlg(&window);
            dlg.setModal(true);
            dlg.show();
            fx.advance(2.15, here);
            CHECK(!fx.running() && field->cursor().shape() == prior && !fx.eligible(&dlg));
            dlg.close();
        }
        window.activateWindow();
        QApplication::processEvents();
        fx.setMode(TechChomp::Off);
        for (int i = 0; i < 6; i++)
            click(field, {10, 12});
        CHECK(!fx.running() && fx.count == 0);
        auto *v = fx.version.data();
        click(v, v->rect().center());
        auto *menu = window.findChild<QMenu *>("techChompMenu");
        CHECK(menu && menu->actions().size() == 4);
        menu->actions()[1]->trigger();
        menu->close();
        CHECK(fx.mode == TechChomp::Cable);
        window.activateWindow();
        QApplication::processEvents();
        fx.play();
        bool initial = toggle->isChecked();
        click(toggle, {7, toggle->height() / 2});
        CHECK(toggle->isChecked() != initial && fx.running());
        click(toggle, {7, toggle->height() / 2});
        CHECK(toggle->isChecked() == initial);
        QKeyEvent key(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, "a");
        QApplication::sendEvent(field, &key);
        CHECK(!fx.running() && field->text().contains("a"));
        field->clear();
        fx.setMode(TechChomp::Cable);
        fx.bag.clear();
        for (int round = 0; round < 2; ++round) {
            QSet<int> seen;
            for (int i = 0; i < 8; i++) {
                int old = fx.person;
                fx.play();
                CHECK(fx.running() && old != fx.person && fx.corner >= 0 && fx.corner < 4);
                seen.insert(fx.person);
                fx.stop();
            }
            CHECK(seen.size() == 8);
        }
        for (int index = 0; index < 8; index++)
            for (int k = 0; k < 4; k++) {
                fx.play();
                fx.person = index;
                fx.corner = k;
                fx.dir = k % 2 ? -1 : 1;
                const QPointF target(k % 2 ? 245 : 881, k < 2 ? 444 : 172);
                for (double t : {.32, .8, 1.06, 1.49, 1.94, 2.17, 3.12}) {
                    fx.updateTarget(t, target);
                    QImage frame(area->size(), QImage::Format_ARGB32_Premultiplied);
                    frame.fill(Qt::transparent);
                    QPainter painter(&frame);
                    fx.renderFrame(painter, t, target);
                    painter.end();
                    CHECK(fx.running() && fx.anchor == target);
                    if (index == 2 && k == 2 && (t == 1.06 || t == 1.49 || t == 2.17))
                        area->grab().save(QString("chomp-%1.png").arg(qRound(t * 100)));
                }
                fx.stop();
            }
        fx.setMode(TechChomp::Chase);
        fx.play();
        fx.head = {180, 80};
        fx.updateTarget(.01, {450, 240});
        fx.updateTarget(.02, {1, 240});
        CHECK(fx.dir == -1);
        fx.advance(5.1, here);
        CHECK(!fx.running());
        fx.setMode(TechChomp::Cable);
        fx.play();
        fx.advance(.4, area->mapToGlobal(QPoint(-10, -10)));
        CHECK(!fx.running());
        return 0;
    }
};
