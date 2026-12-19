#include "GlEffectBackend.h"

#include "destiny/render/Effects.h"

#include <QCoreApplication>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLShaderProgram>
#include <QSurfaceFormat>
#include <QThread>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <map>
#include <unordered_map>

namespace destiny::ui {

namespace {

QSurfaceFormat glFormat()
{
    QSurfaceFormat f;
    f.setRenderableType(QSurfaceFormat::OpenGL);
    f.setVersion(3, 3);
    f.setProfile(QSurfaceFormat::CoreProfile);
    return f;
}

constexpr GLenum kScratchUnit = 15;

constexpr const char* kVertex = R"(#version 330 core
void main() {
    // One triangle covering the viewport.
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

constexpr const char* kPrelude = R"(#version 330 core
uniform sampler2D u_input;
uniform sampler2D u_prev;
out vec4 o_color;
ivec2 outPixel() { return ivec2(gl_FragCoord.xy); }
ivec2 inputSize() { return textureSize(u_input, 0); }
ivec2 prevSize() { return textureSize(u_prev, 0); }
vec4 fetchOrZero(sampler2D t, ivec2 p) {
    ivec2 s = textureSize(t, 0);
    if (p.x < 0 || p.y < 0 || p.x >= s.x || p.y >= s.y) return vec4(0.0);
    return texelFetch(t, p, 0);
}
vec4 inputAt(ivec2 p) { return fetchOrZero(u_input, p); }
vec4 prevAt(ivec2 p) { return fetchOrZero(u_prev, p); }
vec4 prevClamped(ivec2 p) { return texelFetch(u_prev, clamp(p, ivec2(0), prevSize() - 1), 0); }
vec4 bilinearOrZero(sampler2D t, vec2 pos) {
    vec2 f = pos - 0.5;
    vec2 fl = floor(f);
    ivec2 i = ivec2(fl);
    vec2 a = f - fl;
    vec4 top = mix(fetchOrZero(t, i), fetchOrZero(t, i + ivec2(1, 0)), a.x);
    vec4 bottom = mix(fetchOrZero(t, i + ivec2(0, 1)), fetchOrZero(t, i + ivec2(1, 1)), a.x);
    return mix(top, bottom, a.y);
}
vec4 inputBilinear(vec2 pos) { return bilinearOrZero(u_input, pos); }
vec4 prevBilinear(vec2 pos) { return bilinearOrZero(u_prev, pos); }
vec4 effect();
void main() { o_color = effect(); }
)";

} // namespace

struct GlEffectBackend::Job {
    render::GpuPlan plan;
    std::vector<float> input;
    int width = 0;
    int height = 0;
    std::promise<std::optional<std::vector<float>>> result;
};

/// Everything that lives on the OpenGL thread.
struct GlEffectBackend::Gl {
    QOpenGLContext context;
    QOpenGLExtraFunctions* f = nullptr;
    GLuint vao = 0;
    std::unordered_map<std::string, std::unique_ptr<QOpenGLShaderProgram>> programs;

    QOpenGLShaderProgram* program(const std::string& body)
    {
        auto& slot = programs[body];
        if (!slot) {
            auto p = std::make_unique<QOpenGLShaderProgram>();
            if (!p->addShaderFromSourceCode(QOpenGLShader::Vertex, kVertex) ||
                !p->addShaderFromSourceCode(QOpenGLShader::Fragment, QByteArray(kPrelude) + body.c_str()) ||
                !p->link()) {
                qWarning("GPU effect shader failed: %s", qPrintable(p->log()));
                programs.erase(body);
                return nullptr;
            }
            slot = std::move(p);
        }
        return slot.get();
    }

    GLuint texture(int w, int h, const float* data)
    {
        GLuint t = 0;
        f->glGenTextures(1, &t);
        // A scratch unit: creating a texture must not replace what the
        // shader's units (input, previous pass, tables) are bound to.
        f->glActiveTexture(GL_TEXTURE0 + kScratchUnit);
        f->glBindTexture(GL_TEXTURE_2D, t);
        f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        f->glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        f->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, w, h, 0, GL_RGBA, GL_FLOAT, data);
        return t;
    }

    /// Runs the passes; the result of the last one, read back.
    std::optional<std::vector<float>> run(const Job& job)
    {
        while (f->glGetError() != GL_NO_ERROR) {
        }
        std::vector<GLuint> textures;
        GLuint fbo = 0;
        f->glGenFramebuffers(1, &fbo);
        auto cleanup = [&] {
            f->glBindFramebuffer(GL_FRAMEBUFFER, 0);
            f->glDeleteFramebuffers(1, &fbo);
            if (!textures.empty()) {
                f->glDeleteTextures(static_cast<GLsizei>(textures.size()), textures.data());
            }
        };
        const GLuint input = texture(job.width, job.height, job.input.data());
        textures.push_back(input);
        GLuint prev = input;
        int outW = job.width;
        int outH = job.height;
        for (const render::GpuPass& pass : job.plan.passes) {
            QOpenGLShaderProgram* prog = program(pass.shader);
            if (!prog || pass.width <= 0 || pass.height <= 0) {
                cleanup();
                return std::nullopt;
            }
            const GLuint out = texture(pass.width, pass.height, nullptr);
            textures.push_back(out);
            f->glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            f->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, out, 0);
            if (f->glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                cleanup();
                return std::nullopt;
            }
            f->glViewport(0, 0, pass.width, pass.height);
            prog->bind();
            f->glActiveTexture(GL_TEXTURE0);
            f->glBindTexture(GL_TEXTURE_2D, input);
            prog->setUniformValue("u_input", 0);
            f->glActiveTexture(GL_TEXTURE1);
            f->glBindTexture(GL_TEXTURE_2D, prev);
            prog->setUniformValue("u_prev", 1);
            int unit = 2;
            for (const render::GpuTable& table : pass.tables) {
                const int entries = static_cast<int>(table.rgba.size() / 4);
                const GLuint t = texture(std::max(1, entries), 1, table.rgba.data());
                textures.push_back(t);
                f->glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
                f->glBindTexture(GL_TEXTURE_2D, t);
                prog->setUniformValue(table.name.c_str(), unit);
                ++unit;
            }
            for (const auto& [name, v] : pass.floats) {
                const int loc = prog->uniformLocation(name.c_str());
                switch (v.size()) {
                case 1: f->glUniform1fv(loc, 1, v.data()); break;
                case 2: f->glUniform2fv(loc, 1, v.data()); break;
                case 3: f->glUniform3fv(loc, 1, v.data()); break;
                case 4: f->glUniform4fv(loc, 1, v.data()); break;
                case 9: f->glUniformMatrix3fv(loc, 1, GL_FALSE, v.data()); break;
                default: break;
                }
            }
            for (const auto& [name, v] : pass.ints) {
                const int loc = prog->uniformLocation(name.c_str());
                switch (v.size()) {
                case 1: f->glUniform1iv(loc, 1, v.data()); break;
                case 2: f->glUniform2iv(loc, 1, v.data()); break;
                case 3: f->glUniform3iv(loc, 1, v.data()); break;
                case 4: f->glUniform4iv(loc, 1, v.data()); break;
                default: break;
                }
            }
            f->glBindVertexArray(vao);
            f->glDrawArrays(GL_TRIANGLES, 0, 3);
            prev = out;
            outW = pass.width;
            outH = pass.height;
        }
        std::vector<float> pixels(static_cast<std::size_t>(outW) * static_cast<std::size_t>(outH) * 4);
        f->glPixelStorei(GL_PACK_ALIGNMENT, 4);
        f->glReadPixels(0, 0, outW, outH, GL_RGBA, GL_FLOAT, pixels.data());
        const GLenum err = f->glGetError();
        cleanup();
        if (err != GL_NO_ERROR) {
            qWarning("GPU effect: OpenGL error 0x%x", err);
            return std::nullopt;
        }
        return pixels;
    }
};

std::shared_ptr<GlEffectBackend> GlEffectBackend::create(QString* error)
{
    std::shared_ptr<GlEffectBackend> b(new GlEffectBackend());
    if (!b->start(error)) {
        return nullptr;
    }
    b->selfTest();
    if (b->m_enabled.empty()) {
        if (error) {
            *error = QObject::tr("GPU の結果が CPU と一致しないため、使用しません（%1）").arg(b->m_notes.join(QStringLiteral("、")));
        }
        return nullptr;
    }
    return b;
}

bool GlEffectBackend::start(QString* error)
{
    // The surface belongs to the GUI thread; the context to our own thread.
    m_surface = new QOffscreenSurface();
    m_surface->setFormat(glFormat());
    m_surface->create();
    if (!m_surface->isValid()) {
        if (error) {
            *error = QObject::tr("OpenGL の描画先を作れません");
        }
        return false;
    }
    std::promise<QString> ready;
    auto started = ready.get_future();
    m_thread = std::thread([this, &ready] {
        Gl gl;
        gl.context.setFormat(glFormat());
        if (!gl.context.create() || !gl.context.makeCurrent(m_surface)) {
            ready.set_value(QObject::tr("OpenGL 3.3 を使えません"));
            return;
        }
        const QSurfaceFormat got = gl.context.format();
        if (got.majorVersion() * 10 + got.minorVersion() < 33) {
            ready.set_value(QObject::tr("OpenGL %1.%2 では使えません（3.3 以上が必要）").arg(got.majorVersion()).arg(got.minorVersion()));
            gl.context.doneCurrent();
            return;
        }
        gl.f = gl.context.extraFunctions();
        gl.f->glGenVertexArrays(1, &gl.vao);
        GLint maxTex = 0;
        gl.f->glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
        m_maxTexture = maxTex;
        m_renderer = QStringLiteral("%1 (%2)")
                         .arg(QString::fromLatin1(reinterpret_cast<const char*>(gl.f->glGetString(GL_RENDERER))),
                              QString::fromLatin1(reinterpret_cast<const char*>(gl.f->glGetString(GL_VERSION))));
        ready.set_value(QString());
        while (true) {
            std::shared_ptr<Job> job;
            {
                std::unique_lock lock(m_mutex);
                m_wake.wait(lock, [this] { return m_stop || !m_jobs.empty(); });
                if (m_stop && m_jobs.empty()) {
                    break;
                }
                job = std::move(m_jobs.front());
                m_jobs.pop_front();
            }
            std::optional<std::vector<float>> out;
            try {
                out = gl.run(*job);
            } catch (...) {
                out.reset();
            }
            job->result.set_value(std::move(out));
        }
        gl.programs.clear();
        gl.f->glDeleteVertexArrays(1, &gl.vao);
        gl.context.doneCurrent();
    });
    const QString problem = started.get();
    if (!problem.isEmpty()) {
        m_thread.join();
        if (error) {
            *error = problem;
        }
        return false;
    }
    return true;
}

GlEffectBackend::~GlEffectBackend()
{
    if (m_thread.joinable()) {
        {
            const std::lock_guard lock(m_mutex);
            m_stop = true;
        }
        m_wake.notify_all();
        m_thread.join();
    }
    if (m_surface) {
        // The surface must be destroyed on the GUI thread.
        if (QCoreApplication::instance() && QThread::currentThread() != QCoreApplication::instance()->thread()) {
            m_surface->deleteLater();
        } else {
            delete m_surface;
        }
    }
}

std::optional<std::vector<float>> GlEffectBackend::run(const render::GpuPlan& plan, const std::vector<float>& input,
                                                       int width, int height)
{
    if (plan.passes.empty() || width <= 0 || height <= 0 || width > m_maxTexture || height > m_maxTexture) {
        return std::nullopt;
    }
    for (const auto& p : plan.passes) {
        if (p.width > m_maxTexture || p.height > m_maxTexture) {
            return std::nullopt;
        }
    }
    auto job = std::make_shared<Job>();
    job->plan = plan;
    job->input = input;
    job->width = width;
    job->height = height;
    auto future = job->result.get_future();
    {
        const std::lock_guard lock(m_mutex);
        if (m_stop) {
            return std::nullopt;
        }
        m_jobs.push_back(job);
    }
    m_wake.notify_one();
    // A driver that hangs must not freeze the preview or the export forever.
    if (future.wait_for(std::chrono::seconds(20)) != std::future_status::ready) {
        m_disabled = true;
        render::reportEffectError("GPU", "GPU の処理が 20 秒以上終わらないため、CPU に切り替えました");
        return std::nullopt;
    }
    return future.get();
}

bool GlEffectBackend::supports(std::string_view type) const
{
    return !m_disabled && m_enabled.find(type) != m_enabled.end();
}

std::vector<std::string> GlEffectBackend::enabledEffects() const
{
    return {m_enabled.begin(), m_enabled.end()};
}

bool GlEffectBackend::process(render::EffectedImage& img, const model::Effect& effect, const render::EffectContext& ctx)
{
    if (m_disabled || img.image.empty()) {
        return false;
    }
    const auto plan = render::gpuPlanFor(img.image.width, img.image.height, effect, ctx);
    if (!plan || plan->passes.empty()) {
        return false;
    }
    const auto out = run(*plan, render::toPremultipliedFloat(img.image), img.image.width, img.image.height);
    if (!out) {
        if (++m_failuresInRow >= 3 && !m_disabled.exchange(true)) {
            render::reportEffectError(effect.type, "GPU の処理に 3 回続けて失敗したため、CPU に切り替えました");
        }
        return false; // this frame: the CPU does it
    }
    m_failuresInRow = 0;
    const render::GpuPass& last = plan->passes.back();
    img.image = render::fromPremultipliedFloat(*out, last.width, last.height);
    img.offsetX += plan->offsetX;
    img.offsetY += plan->offsetY;
    ++m_processed;
    return true;
}

void GlEffectBackend::selfTest()
{
    // A picture with gradients, sharp edges and transparent / half-transparent parts.
    RgbaImage test(41, 29);
    for (int y = 0; y < test.height; ++y) {
        for (int x = 0; x < test.width; ++x) {
            std::uint8_t* p = test.pixel(x, y);
            p[0] = static_cast<std::uint8_t>(x * 6);
            p[1] = static_cast<std::uint8_t>(y * 8);
            p[2] = static_cast<std::uint8_t>((x / 5 + y / 5) % 2 ? 230 : 20);
            p[3] = static_cast<std::uint8_t>(x < 4 ? 0 : (y < 4 ? 128 : 255));
        }
    }
    render::EffectContext ctx;
    ctx.localSeconds = 0.3;
    ctx.scaleX = ctx.scaleY = 0.5;
    for (const std::string& type : render::gpuCapableEffects()) {
        const model::EffectInfo* info = model::findEffectInfo(type);
        const render::VideoEffectProcessor* cpu = render::findVideoProcessor(type);
        if (!info || !cpu) {
            continue;
        }
        model::Effect e = model::makeEffect(*info);
        // Values that change something for the adjustment effects.
        for (const auto& [key, value] : std::initializer_list<std::pair<const char*, double>>{
                 {"brightness", 12}, {"saturation", 140}, {"hue", 25}, {"temperature", 30}, {"radius", 6},
                 {"amount", 150}, {"size", 6}}) {
            if (info->paramForNumericKey(key)) {
                e.params[key] = value;
            }
        }
        model::normalizeEffect(e);
        render::EffectedImage a;
        a.image = test;
        cpu->process(a, e, ctx);
        render::EffectedImage b;
        b.image = test;
        const auto plan = render::gpuPlanFor(test.width, test.height, e, ctx);
        const auto out = plan ? run(*plan, render::toPremultipliedFloat(test), test.width, test.height) : std::nullopt;
        if (!out) {
            m_notes << QObject::tr("%1：GPU で実行できません").arg(QString::fromStdString(type));
            continue;
        }
        b.image = render::fromPremultipliedFloat(*out, plan->passes.back().width, plan->passes.back().height);
        int worst = 0;
        if (a.image.width != b.image.width || a.image.height != b.image.height) {
            worst = 256;
        } else {
            for (std::size_t i = 0; i < a.image.pixels.size(); i += 4) {
                const int alpha = std::abs(a.image.pixels[i + 3] - b.image.pixels[i + 3]);
                worst = std::max(worst, alpha);
                if (a.image.pixels[i + 3] > 8 && b.image.pixels[i + 3] > 8) { // colour of invisible pixels does not matter
                    for (std::size_t c = 0; c < 3; ++c) {
                        worst = std::max(worst, std::abs(a.image.pixels[i + c] - b.image.pixels[i + c]));
                    }
                }
            }
        }
        if (worst <= 3) {
            m_enabled.insert(type);
        } else {
            m_notes << QObject::tr("%1：CPU との差 %2").arg(QString::fromStdString(type)).arg(worst);
        }
    }
}

} // namespace destiny::ui
