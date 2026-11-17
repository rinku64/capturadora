#include "audio.h"

#include <QMetaObject>
#include <QtMath>

#include <pipewire/impl-module.h>
#include <pipewire/pipewire.h>
#include <spa/param/props.h>
#include <spa/pod/builder.h>

namespace {

// 256 frames at 48 kHz is about 5 ms per hop: as small as the card's USB audio
// holds without crackling (the old pw-loopback setup ran at 15 ms).
constexpr const char *kLatency = "256/48000";
constexpr const char *kOutputName = "capturadora.salida";

QString prop(const spa_dict *props, const char *key) {
    const char *value = props ? spa_dict_lookup(props, key) : nullptr;
    return value ? QString::fromUtf8(value) : QString();
}

void onGlobal(void *data, uint32_t id, uint32_t, const char *type, uint32_t, const spa_dict *props) {
    if (strcmp(type, PW_TYPE_INTERFACE_Node) != 0)
        return;
    auto *audio = static_cast<Audio *>(data);
    const QString name = prop(props, PW_KEY_NODE_NAME);
    if (Audio::isCardSource(name, prop(props, PW_KEY_MEDIA_CLASS)))
        audio->sourceAppeared(id, name);
    else if (name == kOutputName)
        audio->outputAppeared(id);
}

void onGlobalRemove(void *data, uint32_t id) { static_cast<Audio *>(data)->nodeRemoved(id); }

const pw_registry_events kRegistryEvents = {
    .version = PW_VERSION_REGISTRY_EVENTS,
    .global = onGlobal,
    .global_remove = onGlobalRemove,
};

} // namespace

Audio::Audio(QObject *parent) : QObject(parent), m_settings("omarchy", "capturadora") {
    m_volume = clampVolume(m_settings.value("volume", 0.37).toDouble());
    m_muted = m_settings.value("muted", false).toBool();

    // Waits a moment so a picture that only hiccups doesn't restart the sound.
    m_stopReading.setSingleShot(true);
    m_stopReading.setInterval(1000);
    connect(&m_stopReading, &QTimer::timeout, this, [this] {
        pw_thread_loop_lock(m_loop);
        updateLoopback();
        pw_thread_loop_unlock(m_loop);
    });

    pw_init(nullptr, nullptr);
    m_loop = pw_thread_loop_new("capturadora-audio", nullptr);
    m_context = pw_context_new(pw_thread_loop_get_loop(m_loop),
                               pw_properties_new(PW_KEY_APP_NAME, "Capturadora", nullptr), 0);
    pw_thread_loop_lock(m_loop);
    pw_thread_loop_start(m_loop);
    m_core = pw_context_connect(m_context, nullptr, 0);
    if (m_core) {
        m_registry = pw_core_get_registry(m_core, PW_VERSION_REGISTRY, 0);
        pw_registry_add_listener(m_registry, &m_registryListener, &kRegistryEvents, this);
    }
    pw_thread_loop_unlock(m_loop);
}

Audio::~Audio() {
    if (!m_loop)
        return;
    pw_thread_loop_lock(m_loop);
    if (m_output)
        pw_proxy_destroy(m_output);
    if (m_module)
        pw_impl_module_destroy(m_module);
    if (m_registry) {
        spa_hook_remove(&m_registryListener);
        pw_proxy_destroy(reinterpret_cast<pw_proxy *>(m_registry));
    }
    if (m_core)
        pw_core_disconnect(m_core);
    pw_thread_loop_unlock(m_loop);
    pw_thread_loop_stop(m_loop);
    pw_context_destroy(m_context);
    pw_thread_loop_destroy(m_loop);
}

double Audio::clampVolume(double volume) { return qBound(0.0, qRound(volume * 100) / 100.0, 1.0); }

bool Audio::isCardSource(const QString &nodeName, const QString &mediaClass) {
    return mediaClass == "Audio/Source" && nodeName.contains("Elgato_Systems_Game_Capture_HD60_S");
}

QString Audio::loopbackArguments(const QString &source) {
    // dont-fallback and dont-reconnect: if the card goes, the loopback stays
    // silent instead of WirePlumber wiring it to the default microphone.
    return QString("{ node.description = \"Capturadora\" audio.position = [ FL FR ]"
                   " capture.props = { node.name = \"capturadora.entrada\" target.object = \"%1\""
                   " node.latency = \"%2\" node.dont-fallback = true node.dont-reconnect = true"
                   " stream.dont-remix = true }"
                   " playback.props = { node.name = \"%3\" node.description = \"Capturadora\""
                   " node.latency = \"%2\" media.role = \"Game\" } }")
        .arg(source, kLatency, kOutputName);
}

void Audio::sourceAppeared(uint32_t id, const QString &name) {
    if (!m_sourceName.isEmpty())
        return;
    m_sourceId = id;
    m_sourceName = name;
    updateLoopback();
}

// Runs with the PipeWire loop locked. Reads the card only while it is there
// and pictures (so sound) are arriving.
void Audio::updateLoopback() {
    const bool wanted = !m_sourceName.isEmpty() && !m_noSignal;
    if (wanted && !m_module)
        m_module = pw_context_load_module(m_context, "libpipewire-module-loopback",
                                          loopbackArguments(m_sourceName).toUtf8().constData(), nullptr);
    else if (!wanted && m_module) {
        pw_impl_module_destroy(m_module);
        m_module = nullptr;
    }
    setActive(m_module != nullptr);
}

void Audio::outputAppeared(uint32_t id) {
    if (m_output)
        pw_proxy_destroy(m_output);
    m_outputId = id;
    m_output = static_cast<pw_proxy *>(pw_registry_bind(m_registry, id, PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, 0));
    applyVolume();
}

void Audio::nodeRemoved(uint32_t id) {
    if (m_output && id == m_outputId) {
        pw_proxy_destroy(m_output);
        m_output = nullptr;
    }
    if (!m_sourceName.isEmpty() && id == m_sourceId) {
        m_sourceName.clear();
        updateLoopback();
    }
}

void Audio::setActive(bool active) {
    if (m_active == active)
        return;
    m_active = active;
    QMetaObject::invokeMethod(this, &Audio::activeChanged, Qt::QueuedConnection);
}

void Audio::setVolume(double volume) {
    volume = clampVolume(volume);
    if (qFuzzyCompare(volume + 1, m_volume + 1) && !m_muted)
        return;
    pw_thread_loop_lock(m_loop);
    m_volume = volume;
    m_muted = false;
    applyVolume();
    pw_thread_loop_unlock(m_loop);
    m_settings.setValue("volume", m_volume);
    m_settings.setValue("muted", m_muted);
    emit volumeChanged();
}

void Audio::setMuted(bool muted) {
    if (m_muted == muted)
        return;
    pw_thread_loop_lock(m_loop);
    m_muted = muted;
    applyVolume();
    pw_thread_loop_unlock(m_loop);
    m_settings.setValue("muted", m_muted);
    emit volumeChanged();
}

void Audio::setSignal(bool present) {
    pw_thread_loop_lock(m_loop);
    m_noSignal = !present;
    applyVolume();                 // silent at once when the picture stops
    if (present)
        updateLoopback();          // and reading again with the first picture
    pw_thread_loop_unlock(m_loop);
    if (present)
        m_stopReading.stop();
    else
        m_stopReading.start();
}

// Runs with the PipeWire loop locked.
void Audio::applyVolume() {
    if (!m_output)
        return;
    // PipeWire volumes are linear; Omarchy's slider (and ours) is cubic, so 37 %
    // here sounds like 37 % there.
    const float linear = float(m_volume * m_volume * m_volume);
    float volumes[2] = {linear, linear};
    uint8_t storage[512];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage, sizeof storage);
    auto *pod = static_cast<spa_pod *>(spa_pod_builder_add_object(
        &builder, SPA_TYPE_OBJECT_Props, SPA_PARAM_Props,
        SPA_PROP_channelVolumes, SPA_POD_Array(sizeof(float), SPA_TYPE_Float, 2, volumes),
        SPA_PROP_mute, SPA_POD_Bool(m_muted || m_noSignal)));
    pw_node_set_param(reinterpret_cast<pw_node *>(m_output), SPA_PARAM_Props, 0, pod);
}
