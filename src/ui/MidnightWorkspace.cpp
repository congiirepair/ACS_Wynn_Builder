#include "ui/MidnightWorkspace.h"
#include <QApplication>
#include <QCursor>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QOffscreenSurface>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QOpenGLWidget>
#include <memory>
#include <QPainter>
#include <QVBoxLayout>
#include <cmath>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
bool motionEnabled() {
#ifdef Q_OS_WIN
    BOOL enabled = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) && !enabled)
        return false;
#endif
    return QGuiApplication::platformName() != "offscreen";
}

QSurfaceFormat waveFormat() {
    QSurfaceFormat format;
    format.setRenderableType(QSurfaceFormat::OpenGL);
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setSwapInterval(1);
    return format;
}

// Probe before adding a GL widget. Even an invisible GL widget can switch
// the whole top-level window to GL composition, including its sign-in form.
bool hardwareAvailable() {
    if (qEnvironmentVariableIntValue("ACS_DISABLE_GPU"))
        return false;
    QOpenGLContext probe;
    probe.setFormat(waveFormat());
    if (!probe.create() || probe.isOpenGLES() || probe.format().version() < qMakePair(3, 3))
        return false;
    QOffscreenSurface target;
    target.setFormat(probe.format());
    target.create();
    if (!target.isValid() || !probe.makeCurrent(&target))
        return false;
    const QByteArray renderer =
        QByteArray(reinterpret_cast<const char *>(probe.functions()->glGetString(GL_RENDERER))).toLower();
    probe.doneCurrent();
    return !renderer.isEmpty() && !renderer.contains("llvmpipe") && !renderer.contains("softpipe") &&
           !renderer.contains("swiftshader") && !renderer.contains("gdi generic") &&
           !renderer.contains("microsoft basic");
}

const char *fragmentSource = R"GLSL(#version 330
uniform vec2 mouse;
uniform float phase;
uniform vec2 dims;
uniform float seconds;
uniform float scale;
out vec4 color;
vec2 ribbon(float a, float b, float strength, float v) {
    float span=b-a,d=v-a,e=v-b;
    float thickness=.003+.016*abs(span);
    float k=d/thickness, j=e/thickness;
    float rim=(.55/(1.+k*k)+.13/(1.+j*j));
    float light=(.21/(1.+180.*d*d)+.09/(1.+340.*e*e));
    if(d*e<0.) light+=.10+.16*e*e/(span*span);
    return strength*vec2(light,rim);
}

void main() {
    float u=(gl_FragCoord.x-.5)/dims.x,v=1.-(gl_FragCoord.y+.5)/dims.y;
    float px=mouse.x,py=mouse.y;
    float s=u-.052*px+.036*sin(phase*.65);
    float dist=u-(.5+.48*px);
    float pull=exp(-9.*dist*dist);
    float offset=py*.081*(.56+.84*pull)+.036*px*cos(7.*s+phase*.33)-.025*pull;
    float a=.598-.54*s+.109*sin(6.6*s-1.50+phase*.52)+.042*sin(11.*s+1.4+phase*.80);
    float b=.64-.6*s+.118*sin(6.2*s-.30+phase*.46)+.054*sin(11.1*s+phase);
    float mid=.575-.49*s+.154*sin(s*6.-1.3+.46*sin(phase))+.022*sin(13.*s-phase);
    vec2 f=ribbon(a+offset,b+offset+.037*cos(phase-s*5.),.87+.32*sin(phase*1.6+8.*s),v)
        +ribbon(mid+.055+.05*cos(phase+s*7.)+.65*offset,mid+.23*sin(6.*s+phase*.5)+.075+.5*offset,.62+.23*cos(6.*s+phase),v)
        +ribbon(.76-.72*s+.12*sin(5.*s+phase*.72)+offset*1.26,.55-.36*s+.15*sin(8.*s+.6+phase*.74)+offset*1.35,.45+.22*sin(9.*s-phase),v);
    float sky=.28/(1.+5.*(u-.62)*(u-.62)+9.*(v-.24)*(v-.24))
                +(.16*pull+.08)/(1.+24.*(v-.5-.5*py)*(v-.5-.5*py));
    vec3 rgb=vec3(3.+13.*f.x+118.*f.y,8.+54.*sky+84.*f.x+154.*f.y,21.+140.*sky+178.*f.x+152.*f.y);
    // One soft speck per cell keeps the cost independent of particle count.
    vec2 tile=(vec2(u,v)-mouse*vec2(.024,.017)-vec2(0.,seconds*.004))*vec2(10.,8.);
    vec2 cell=floor(tile);
    float seed=dot(cell,vec2(11.,93.));
    vec2 center=.16+.68*fract(sin(seed+vec2(3.,47.))*437.17);
    center.x+=.085*sin(seed+seconds*.11);
    float radius=length((fract(tile)-center)*dims/vec2(10.,8.))/scale;
    float alpha=(1.-smoothstep(.35,1.42,radius))*(40.+33.*cos(seed+seconds*.72))/255.;
    color=vec4(mix(rgb,vec3(175.,219.,255.),alpha)/255.,1.);
}
)GLSL";

// A separate backing texture lets Qt reuse the unchanged form above it.
class WaveSurface final : public QOpenGLWidget {
public:
    explicit WaveSurface(QWidget *parent) : QOpenGLWidget(parent) {
        setObjectName("midnightGpu");
        setFormat(waveFormat());
        setAttribute(Qt::WA_TransparentForMouseEvents);
        lower();
    }
    ~WaveSurface() override {
        releaseResources();
    }

    void advance(double time, QPointF pos) {
        seconds = time;
        pointer = pos;
        update();
    }
    bool ready() const {
        return isValid() && program && program->isLinked() && vao.isCreated();
    }

private:
    void releaseResources() {
        if (!program)
            return;
        disconnect(cleanup);
        makeCurrent();
        vao.destroy();
        program.reset();
        doneCurrent();
    }
    void initializeGL() override {
        cleanup =
            connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &WaveSurface::releaseResources);
        program = std::make_unique<QOpenGLShaderProgram>();
        if (!program->addShaderFromSourceCode(QOpenGLShader::Vertex, R"GLSL(#version 330
            void main() {
                vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));
                gl_Position=vec4(2.*p-1.,0.,1.);
            })GLSL") ||
            !program->addShaderFromSourceCode(QOpenGLShader::Fragment, fragmentSource) || !program->link())
            return;
        vao.create();
    }
    void paintGL() override {
        if (!ready() || !program->bind())
            return;
        const float scale = float(devicePixelRatioF());
        vao.bind();
        program->setUniformValue("phase", float(1.85 * std::sin(seconds * .148)));
        program->setUniformValue("seconds", float(seconds));
        program->setUniformValue("mouse", QVector2D(pointer));
        program->setUniformValue("dims", QVector2D(width() * scale, height() * scale));
        program->setUniformValue("scale", scale);
        context()->functions()->glDrawArrays(GL_TRIANGLES, 0, 3);
        vao.release();
        program->release();
    }
    QMetaObject::Connection cleanup;
    std::unique_ptr<QOpenGLShaderProgram> program;
    QOpenGLVertexArrayObject vao;
    QPointF pointer;
    double seconds = 0;
};

QLabel *centeredLabel(const QString &text, const char *name) {
    auto *label = new QLabel(text);
    label->setObjectName(name);
    label->setTextFormat(Qt::PlainText);
    label->setAlignment(Qt::AlignCenter);
    return label;
}
}

MidnightWorkspace::MidnightWorkspace(QWidget *parent) : QWidget(parent) {
    setObjectName("midnightWorkspace");
    setAttribute(Qt::WA_OpaquePaintEvent);
    if (motionEnabled() && hardwareAvailable())
        surface = new WaveSurface(this);
    auto *shell = new QHBoxLayout(this);
    shell->setContentsMargins(0, 0, 0, 0);
    shell->setSpacing(0);
    sidebar = new QFrame;
    sidebar->setObjectName("navigationRail");
    sidebar->setFixedWidth(192);
    shell->addWidget(sidebar);
    navigation = new QVBoxLayout(sidebar);
    navigation->setContentsMargins(10, 20, 10, 14);
    navigation->setSpacing(6);
    navigation->addWidget(centeredLabel("Spectrum", "spectrumBrand"));

    auto *brand = new QHBoxLayout;
    brand->setSpacing(8);
    brand->setObjectName("wifiBrand");
    brand->addStretch();
    auto *wifi = new QLabel;
    wifi->setObjectName("brandIcon");
    wifi->setPixmap(QIcon(":/wifi.svg").pixmap(24, 24));
    brand->addWidget(wifi);
    brand->addWidget(centeredLabel("ACS WiFi", "appName"));
    brand->addStretch();
    navigation->addLayout(brand);
    navigation->addSpacing(16);

    content = new QVBoxLayout;
    content->setSpacing(0);
    shell->addLayout(content, 1);
    header = new QFrame;
    header->setObjectName("workspaceHeader");
    heading = new QGridLayout(header);
    heading->setContentsMargins(14, 10, 14, 10);
    // An empty action column has no spacing in QGridLayout. Keep both gaps
    // zero so hiding a button cannot shift the center of the title.
    heading->setHorizontalSpacing(0);
    heading->setColumnStretch(0, 1);
    heading->setColumnStretch(2, 1);
    title = centeredLabel({}, "workspaceTitle");
    heading->addWidget(title, 0, 1);
    header->setMinimumHeight(62);
    content->addWidget(header);

    timer.setTimerType(Qt::PreciseTimer);
    connect(&timer, &QTimer::timeout, this, &MidnightWorkspace::animate);
}

void MidnightWorkspace::setHeaderAction(QWidget *action, Qt::Alignment side) {
    heading->addWidget(action, 0, side == Qt::AlignLeft ? 0 : 2, side | Qt::AlignVCenter);
}

void MidnightWorkspace::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    window()->installEventFilter(this);
    syncTimer();
    QTimer::singleShot(0, this, [this] {
        if (surface && isVisible() && !static_cast<WaveSurface *>(surface)->ready()) {
            surface->hide();
            surface->deleteLater();
            surface = nullptr;
            prepareImage();
            update();
        }
        syncTimer();
    });
}

bool MidnightWorkspace::eventFilter(QObject *watched, QEvent *event) {
    // Windows can grant focus after the first show event or after the
    // splash closes. Activation events belong to the top-level window.
    if (watched == window()) {
        if (event->type() == QEvent::WindowDeactivate)
            timer.stop();
        if (event->type() == QEvent::WindowActivate || event->type() == QEvent::WindowStateChange)
            QTimer::singleShot(0, this, &MidnightWorkspace::syncTimer);
    }
    return QWidget::eventFilter(watched, event);
}

void MidnightWorkspace::syncTimer() {
    if (!isVisible() || !window()->isActiveWindow() || window()->isMinimized() || !motionEnabled()) {
        timer.stop();
    } else if (!timer.isActive()) {
        elapsed.start();
        activity.start();
        timer.start(surface ? 16 : 33);
    }
}

void MidnightWorkspace::hideEvent(QHideEvent *event) {
    timer.stop();
    window()->removeEventFilter(this);
    QWidget::hideEvent(event);
}

void MidnightWorkspace::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    sidebar->setFixedWidth(width() < 1000 ? 180 : 196);
    if (surface)
        surface->setGeometry(rect());
    else
        prepareImage();
}

void MidnightWorkspace::prepareImage() {
    // Bound the cost independently of the screen resolution and DPI.
    const int w = motionEnabled() ? 320 : 512;
    waves = QImage(w, qBound(120, w * height() / qMax(1, width()), w), QImage::Format_RGB32);
    renderWaves();
}

void MidnightWorkspace::animate() {
    if (!window()->isActiveWindow() || window()->isMinimized() || !isVisible()) {
        timer.stop();
        return;
    }
    const double dt = qMin(0.09, elapsed.restart() * .001);
    const auto p = mapFromGlobal(QCursor::pos());
    const QPointF target =
        rect().contains(p) ? QPointF(2.0 * p.x() / width() - 1, 2.0 * p.y() / height() - 1) : QPointF();
    if (target != lastTarget) {
        activity.restart();
        lastTarget = target;
    }
    const bool moving = activity.elapsed() < 1500;
    const int interval = surface ? (moving ? 16 : 33) : (moving ? 33 : 67);
    if (timer.interval() != interval)
        timer.setInterval(interval);
    pointer += (target - pointer) * (1.0 - std::exp(-5.3 * dt));
    seconds += dt;
    if (surface) {
        static_cast<WaveSurface *>(surface)->advance(seconds, pointer);
        return;
    }
    renderWaves();
    update();
}

void MidnightWorkspace::renderWaves() {
    // Shade the two edges of each translucent fold. The same continuous
    // surface passes behind the rail, header and both workspace columns.
    using std::cos;
    using std::sin;
    const double phase = 1.85 * sin(seconds * .148);
    const double px = pointer.x(), py = pointer.y();
    const int w = waves.width(), h = waves.height();
    auto *pixels = reinterpret_cast<QRgb *>(waves.bits());
    const auto stride = waves.bytesPerLine() / sizeof(QRgb);
    for (int x = 0; x < w; ++x) {
        const double u = double(x) / w;
        const double s = u - .052 * px + .036 * sin(phase * .65);
        const double dist = u - (.5 + .48 * px);
        const double pull = std::exp(-9 * dist * dist);
        const double offset =
            py * .081 * (.56 + .84 * pull) + .036 * px * cos(7 * s + phase * .33) - .025 * pull;
        const double a = .598 - .54 * s + .109 * sin(6.6 * s - 1.50 + phase * .52) +
                         .042 * sin(11 * s + 1.4 + phase * .80);
        const double b =
            .64 - .6 * s + .118 * sin(6.2 * s - .30 + phase * .46) + .054 * sin(11.1 * s + phase);
        const double mid =
            .575 - .49 * s + .154 * sin(s * 6 - 1.3 + .46 * sin(phase)) + .022 * sin(13 * s - phase);
        struct Fold {
            double start, end, strength;
        };
        const Fold folds[] = {
            {a + offset, b + offset + .037 * cos(phase - s * 5), .87 + .32 * sin(phase * 1.6 + 8 * s)},
            {mid + .055 + .05 * cos(phase + s * 7) + .65 * offset,
             mid + .23 * sin(6 * s + phase * .5) + .075 + .5 * offset, .62 + .23 * cos(6 * s + phase)},
            {.76 - .72 * s + .12 * sin(5 * s + phase * .72) + offset * 1.26,
             .55 - .36 * s + .15 * sin(8 * s + .6 + phase * .74) + offset * 1.35,
             .45 + .22 * sin(9 * s - phase)}};
        for (int y = 0; y < h; ++y) {
            const double v = double(y) / h;
            double light = 0, rim = 0;
            for (const auto &fold : folds) {
                const double span = fold.end - fold.start;
                const double d = v - fold.start, e = v - fold.end;
                const double thickness = .003 + .016 * std::abs(span);
                const double k = d / thickness, j = e / thickness;
                rim += fold.strength * (.55 / (1 + k * k) + .13 / (1 + j * j));
                light += fold.strength * (.21 / (1 + 180 * d * d) + .09 / (1 + 340 * e * e));
                if (d * e < 0)
                    light += fold.strength * (.10 + .16 * e * e / (span * span));
            }
            const double sky = .28 / (1 + 5 * (u - .62) * (u - .62) + 9 * (v - .24) * (v - .24)) +
                               (.16 * pull + .08) / (1 + 24 * (v - .5 - .5 * py) * (v - .5 - .5 * py));
            pixels[y * stride + x] = qRgb(qMin(255, int(3 + 13 * light + 118 * rim)),
                                          qMin(255, int(8 + 54 * sky + 84 * light + 154 * rim)),
                                          qMin(255, int(21 + 140 * sky + 178 * light + 152 * rim)));
        }
    }
}

void MidnightWorkspace::paintEvent(QPaintEvent *) {
    if (surface)
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(rect(), waves);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    for (int i = 1; i <= 80; ++i) {
        const double x =
            std::fmod(i * .618034 + .012 * std::sin(i + seconds * .11) + pointer.x() * .024, 1.);
        const double y = std::fmod(i * .33877 + seconds * .004 + pointer.y() * .017, 1.);
        p.setBrush(QColor(175, 219, 255, int(40 + 33 * std::cos(i + seconds * .72))));
        p.drawEllipse(QPointF(width() * x, height() * y), .9, .9);
    }
}
