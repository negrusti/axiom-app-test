#include <android/log.h>
#include <jni.h>
#include <linux/can.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <sstream>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

namespace {
constexpr char kLogTag[] = "HeadingReader";
constexpr uint32_t kNmea2000HeadingPgn = 127250U;
constexpr uint32_t kNmea2000PgnMask = 0x1FFFFU;
constexpr float kHeadingRadiansScale = 0.0001f;
constexpr float kRadiansToDegrees = 57.2957795f;

std::atomic<bool> g_running(false);
std::atomic<bool> g_hasHeading(false);
std::atomic<float> g_latestHeading(0.0f);
std::atomic<int> g_socketFd(-1);
std::thread g_readerThread;
std::mutex g_statusMutex;
std::string g_statusMessage = "Idle";

std::string errnoMessage(const char* operation, int errorCode) {
    std::ostringstream out;
    out << operation << " failed: errno=" << errorCode << " (" << strerror(errorCode) << ")";
    if (errorCode == EACCES || errorCode == EPERM) {
        out << " - permission denied; app may need elevated privileges or SELinux policy changes";
    } else if (errorCode == ENODEV) {
        out << " - interface not present";
    } else if (errorCode == EAFNOSUPPORT || errorCode == EPROTONOSUPPORT) {
        out << " - kernel may not expose SocketCAN";
    }
    return out.str();
}

void setStatus(const std::string& status) {
    std::lock_guard<std::mutex> lock(g_statusMutex);
    g_statusMessage = status;
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "%s", status.c_str());
}

std::string getStatus() {
    std::lock_guard<std::mutex> lock(g_statusMutex);
    return g_statusMessage;
}

uint16_t readU16(const uint8_t* data, bool littleEndian) {
    if (littleEndian) {
        return static_cast<uint16_t>(data[0] | (data[1] << 8));
    }
    return static_cast<uint16_t>((data[0] << 8) | data[1]);
}

uint32_t extractPgn(canid_t canId) {
    return static_cast<uint32_t>((canId >> 8) & kNmea2000PgnMask);
}

void readerLoop(std::string interfaceName) {
    setStatus("Opening " + interfaceName + "...");
    __android_log_print(
            ANDROID_LOG_INFO,
            kLogTag,
            "Config iface=%s pgn=%u uid=%d gid=%d",
            interfaceName.c_str(),
            kNmea2000HeadingPgn,
            getuid(),
            getgid());

    int socketFd = socket(PF_CAN, SOCK_RAW, CAN_RAW);
    if (socketFd < 0) {
        int errorCode = errno;
        setStatus(errnoMessage("socket(PF_CAN)", errorCode));
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "socket() failed: %s", strerror(errorCode));
        g_running.store(false);
        return;
    }
    g_socketFd.store(socketFd);

    ifreq ifr{};
    std::snprintf(ifr.ifr_name, IFNAMSIZ, "%s", interfaceName.c_str());
    if (ioctl(socketFd, SIOCGIFINDEX, &ifr) < 0) {
        int errorCode = errno;
        setStatus(errnoMessage("ioctl(SIOCGIFINDEX)", errorCode));
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "ioctl(SIOCGIFINDEX) failed: %s", strerror(errorCode));
        close(socketFd);
        g_socketFd.store(-1);
        g_running.store(false);
        return;
    }

    can_filter filter{};
    filter.can_id = CAN_EFF_FLAG | (kNmea2000HeadingPgn << 8);
    filter.can_mask = CAN_EFF_FLAG | (kNmea2000PgnMask << 8);
    if (setsockopt(socketFd, SOL_CAN_RAW, CAN_RAW_FILTER, &filter, sizeof(filter)) < 0) {
        int errorCode = errno;
        setStatus(errnoMessage("setsockopt(CAN_RAW_FILTER)", errorCode));
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "setsockopt() failed: %s", strerror(errorCode));
        close(socketFd);
        g_socketFd.store(-1);
        g_running.store(false);
        return;
    }

    sockaddr_can address{};
    address.can_family = AF_CAN;
    address.can_ifindex = ifr.ifr_ifindex;
    if (bind(socketFd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
        int errorCode = errno;
        setStatus(errnoMessage("bind(AF_CAN)", errorCode));
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "bind() failed: %s", strerror(errorCode));
        close(socketFd);
        g_socketFd.store(-1);
        g_running.store(false);
        return;
    }

    char pgnText[24];
    std::snprintf(pgnText, sizeof(pgnText), "PGN %u", kNmea2000HeadingPgn);
    setStatus(std::string("Waiting for ") + pgnText + "...");

    while (g_running.load()) {
        can_frame frame{};
        ssize_t bytesRead = read(socketFd, &frame, sizeof(frame));
        if (bytesRead < 0) {
            if (!g_running.load()) {
                break;
            }
            if (errno == EINTR) {
                continue;
            }
            int errorCode = errno;
            setStatus(errnoMessage("read(can_frame)", errorCode));
            __android_log_print(ANDROID_LOG_ERROR, kLogTag, "read() failed: %s", strerror(errorCode));
            break;
        }
        if (bytesRead < static_cast<ssize_t>(sizeof(can_frame))) {
            continue;
        }
        if ((frame.can_id & CAN_EFF_FLAG) == 0) {
            continue;
        }
        if (extractPgn(frame.can_id) != kNmea2000HeadingPgn) {
            continue;
        }
        if (frame.can_dlc < 3) {
            setStatus("PGN 127250 frame too short");
            continue;
        }
        uint16_t rawHeading = readU16(frame.data + 1, true);
        if (rawHeading == 0xFFFFU) {
            setStatus("PGN 127250 heading unavailable");
            continue;
        }
        float heading = static_cast<float>(rawHeading) * kHeadingRadiansScale * kRadiansToDegrees;
        g_latestHeading.store(heading);
        g_hasHeading.store(true);
        setStatus("Receiving PGN 127250 on " + interfaceName);
    }

    int ownedSocket = g_socketFd.exchange(-1);
    if (ownedSocket >= 0) {
        close(ownedSocket);
    }
    g_running.store(false);
}
}  // namespace

extern "C" JNIEXPORT jboolean JNICALL
Java_com_axiom_headingdisplay_HeadingNative_startReader(JNIEnv* env,
                                                        jclass,
                                                        jstring interfaceName) {
    const char* interfaceChars = env->GetStringUTFChars(interfaceName, nullptr);
    std::string interfaceStr = interfaceChars != nullptr ? interfaceChars : "can0";
    if (interfaceChars != nullptr) {
        env->ReleaseStringUTFChars(interfaceName, interfaceChars);
    }

    if (g_running.exchange(true)) {
        setStatus("Already running");
        return JNI_TRUE;
    }

    g_hasHeading.store(false);
    g_latestHeading.store(0.0f);

    g_readerThread = std::thread(
            readerLoop,
            interfaceStr);

    return JNI_TRUE;
}

extern "C" JNIEXPORT void JNICALL
Java_com_axiom_headingdisplay_HeadingNative_stopReader(JNIEnv*, jclass) {
    if (!g_running.exchange(false)) {
        return;
    }

    int socketFd = g_socketFd.exchange(-1);
    if (socketFd >= 0) {
        close(socketFd);
    }

    if (g_readerThread.joinable()) {
        g_readerThread.join();
    }
    setStatus("Stopped");
}

extern "C" JNIEXPORT jfloat JNICALL
Java_com_axiom_headingdisplay_HeadingNative_getLatestHeading(JNIEnv*, jclass) {
    return g_latestHeading.load();
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_axiom_headingdisplay_HeadingNative_hasHeading(JNIEnv*, jclass) {
    return g_hasHeading.load() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_axiom_headingdisplay_HeadingNative_getStatusMessage(JNIEnv* env, jclass) {
    std::string status = getStatus();
    return env->NewStringUTF(status.c_str());
}
