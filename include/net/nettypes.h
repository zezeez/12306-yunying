#ifndef NET_NETTYPES_H
#define NET_NETTYPES_H

// 网络统计项。这些名字被 net 层各域类与 HttpTransport 共用，放在全局作用域，
// 域类与传输层共用同一份统计枚举。
enum NETHELPERSTAT {
    ESUBMIT = 0,
    ESUBMITFAILED,
    ECANDIDATE,
    ECANDIDATEFAILED,
    ENETERR,
    EBADREPLY,
    ENETHELPERSTATMAX,
};

// 弹窗语气。
enum UiMessageType {
    WarningMessage,
    InformationMessage
};

#endif // NET_NETTYPES_H
