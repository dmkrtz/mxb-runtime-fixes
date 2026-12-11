// MX Bikes plugin API structures (ModDataVersion 8, InterfaceVersion 9).
// Layouts follow PiBoSo's mxb_example.c. Every callback also passes the struct
// size, which plugin.cpp checks against sizeof() before using the data.
#pragma once

struct SPluginsBikeEvent_t {
    char  m_szRiderName[100];
    char  m_szBikeID[100];
    char  m_szBikeName[100];
    int   m_iNumberOfGears;
    int   m_iMaxRPM;
    int   m_iLimiter;
    int   m_iShiftRPM;
    float m_fEngineOptTemperature;
    float m_afEngineTemperatureAlarm[2];
    float m_fMaxFuel;
    float m_afSuspMaxTravel[2];
    float m_fSteerLock;
    char  m_szCategory[100];
    char  m_szTrackID[100];
    char  m_szTrackName[100];
    float m_fTrackLength;
    int   m_iType; // 1 = testing, 2 = race, 4 = straight rhythm
};

struct SPluginsBikeSession_t {
    int   m_iSession;
    int   m_iConditions;
    float m_fAirTemperature;
    char  m_szSetupFileName[100];
};

struct SPluginsBikeData_t {
    int   m_iRPM;
    float m_fEngineTemperature;
    float m_fWaterTemperature;
    int   m_iGear;              // 0 = neutral
    float m_fFuel;
    float m_fSpeedometer;       // m/s
    float m_fPosX, m_fPosY, m_fPosZ;
    float m_fVelocityX, m_fVelocityY, m_fVelocityZ;
    float m_fAccelerationX, m_fAccelerationY, m_fAccelerationZ; // G
    float m_aafRot[3][3];
    float m_fYaw, m_fPitch, m_fRoll;
    float m_fYawVelocity, m_fPitchVelocity, m_fRollVelocity;
    float m_afSuspLength[2];
    float m_afSuspVelocity[2];
    int   m_iCrashed;
    float m_fSteer;
    float m_fThrottle;
    float m_fFrontBrake;
    float m_fRearBrake;
    float m_fClutch;
    float m_afWheelSpeed[2];
    int   m_aiWheelMaterial[2];
    float m_fSteerTorque;
};

struct SPluginsBikeLap_t {
    int m_iLapNum;
    int m_iInvalid;
    int m_iLapTime; // ms
    int m_iBest;    // 1 = personal best
};

struct SPluginsBikeSplit_t {
    int m_iSplit;
    int m_iSplitTime; // ms
    int m_iBestDiff;  // ms
};
