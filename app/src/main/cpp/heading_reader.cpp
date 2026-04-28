#include <android/log.h>
#include <jni.h>
#include <linux/can.h>
#include <linux/can/raw.h>
#include <net/if.h>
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

std::atomic<bool> g_running(false);
std::atomic<bool> g_hasHeading(false);
std::atomic<float> g_latestHeading(0.0f);
std::atomic<int> g_socketFd(-1);
std::thread g_readerThread;
std::mutex g_statusMutex;
std::string g_statusMessage = "Idle";

void setStatus(const std::string& status) {
    std::lock_guard<std::mutex> lock(g_statusMutex);
    g_statusMessage = status;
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

uint32_t readU32(const uint8_t* data, bool littleEndian) {
    if (littleEndian) {
        return static_cast<uint32_t>(data[0])
               | (static_cast<uint32_t>(data[1]) << 8)
               | (static_cast<uint32_t>(data[2]) << 16)
               | (static_cast<uint32_t>(data[3]) << 24);
    }
    return (static_cast<uint32_t>(data[0]) << 24)
           | (static_cast<uint32_t>(data[1]) << 16)
           | (static_cast<uint32_t>(data[2]) << 8)
           | static_cast<uint32_t>(data[3]);
}

float readFloat32(const uint8_t* data, bool littleEndian) {
    uint32_t raw = readU32(data, littleEndian);
    float value = 0.0f;
    std::memcpy(&value, &raw, sizeof(value));
    return value;
}

void readerLoop(std::string interfaceName,
                canid_t filterCanId,
                int payloadOffset,
                int decodeMode,
                bool littleEndian,
                float scale,
                float additiveOffset) {
    setStatus("Opening " + interfaceName + "...");

    int socketFd = socket(PF_CAN, SOCK_RAW, CAN_RAW);
    if (socketFd < 0) {
        setStatus("Socket open failed");
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "socket() failed: %s", strerror(errno));
        g_running.store(false);
        return;
    }
    g_socketFd.store(socketFd);

    ifreq ifr{};
    std::snprintf(ifr.ifr_name, IFNAMSIZ, "%s", interfaceName.c_str());
    if (ioctl(socketFd, SIOCGIFINDEX, &ifr) < 0) {
        setStatus("CAN interface missing");
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "ioctl(SIOCGIFINDEX) failed: %s", strerror(errno));
        close(socketFd);
        g_socketFd.store(-1);
        g_running.store(false);
        return;
    }

    can_filter filter{};
    filter.can_id = filterCanId;
    filter.can_mask = CAN_SFF_MASK;
    if (setsockopt(socketFd, SOL_CAN_RAW, CAN_RAW_FILTER, &filter, sizeof(filter)) < 0) {
        setStatus("CAN filter setup failed");
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "setsockopt() failed: %s", strerror(errno));
        close(socketFd);
        g_socketFd.store(-1);
        g_running.store(false);
        return;
    }

    sockaddr_can address{};
    address.can_family = AF_CAN;
    address.can_ifindex = ifr.ifr_ifindex;
    if (bind(socketFd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
        setStatus("CAN bind failed");
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "bind() failed: %s", strerror(errno));
        close(socketFd);
        g_socketFd.store(-1);
        g_running.store(false);
        return;
    }

    char canIdText[16];
    std::snprintf(canIdText, sizeof(canIdText), "0x%03X", static_cast<unsigned int>(filterCanId));
    setStatus(std::string("Waiting for CAN ") + canIdText + "...");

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
            setStatus("CAN read failed");
            __android_log_print(ANDROID_LOG_ERROR, kLogTag, "read() failed: %s", strerror(errno));
            break;
        }
        if (bytesRead < static_cast<ssize_t>(sizeof(can_frame))) {
            continue;
        }
        if ((frame.can_id & CAN_EFF_FLAG) != 0) {
            continue;
        }
        if ((frame.can_id & CAN_SFF_MASK) != filterCanId) {
            continue;
        }
        if (payloadOffset < 0 || payloadOffset >= frame.can_dlc) {
            setStatus("Payload offset out of range");
            continue;
        }

        float heading = 0.0f;
        if (decodeMode == 0) {
            if (payloadOffset + 4 > frame.can_dlc) {
                setStatus("Need 4 bytes for float32");
                continue;
            }
            heading = readFloat32(frame.data + payloadOffset, littleEndian);
        } else {
            if (payloadOffset + 2 > frame.can_dlc) {
                setStatus("Need 2 bytes for u16");
                continue;
            }
            heading = static_cast<float>(readU16(frame.data + payloadOffset, littleEndian));
        }

        heading = heading * scale + additiveOffset;
        g_latestHeading.store(heading);
        g_hasHeading.store(true);
        setStatus("Receiving from " + interfaceName);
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
                                                        jstring interfaceName,
                                                        jint canId,
                                                        jint payloadOffset,
                                                        jint decodeMode,
                                                        jboolean littleEndian,
                                                        jfloat scale,
                                                        jfloat additiveOffset) {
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
            interfaceStr,
            static_cast<canid_t>(canId),
            static_cast<int>(payloadOffset),
            static_cast<int>(decodeMode),
            littleEndian == JNI_TRUE,
            static_cast<float>(scale),
            static_cast<float>(additiveOffset));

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
