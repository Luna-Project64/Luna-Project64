#pragma once

class CAudio
{
    enum
    {
        ai_full = 0x80000000,
        ai_busy = 0x40000000,
    };
public:
    CAudio();
    ~CAudio();

    uint32_t GetLength         ();
    uint32_t GetStatus         ();
    void  LenChanged        ();
    void  InterruptTimerDone();
    void  BusyTimerDone     ();
    void  SendPlayedSamples ();
    void  Reset             ();
    void  SetViIntr         ( uint32_t VI_INTR_TIME );
    void  SetFrequency      ( uint32_t Dacrate, uint32_t System );

private:
    CAudio(const CAudio&);
    CAudio& operator=(const CAudio&);

    bool      StreamSamples     () const;
    uint32_t  TakeBufferAddress ();
    void      SendSamples       ( uint32_t BytesLeft );

    uint32_t  m_SecondBuff;
    uint32_t  m_SecondAddr;
    uint32_t  m_PlayAddr;
    uint32_t  m_PlayLeft;
    uint32_t  m_Status;
    uint32_t  m_BytesPerSecond;
    int32_t   m_CountsPerByte;
    int32_t   m_FramesPerSecond;
    uint32_t  m_DelayedCarry;
};
