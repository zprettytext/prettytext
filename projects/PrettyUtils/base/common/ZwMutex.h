#ifndef _THEFOX_BASE_MUTEX_H_
#define _THEFOX_BASE_MUTEX_H_


class ZwMutex
{
public:
    ZwMutex()
    {
#ifdef WIN32
        InitializeCriticalSection(&_mutex);
#else
        pthread_mutex_init(&_mutex, NULL);
#endif
    }
    ~ZwMutex()
    {
#ifdef WIN32
        DeleteCriticalSection(&_mutex);
#else
		pthread_mutex_destroy(&_mutex);
#endif
    }
    
    void lock()
    {
#ifdef WIN32
        EnterCriticalSection(&_mutex);
#else
        pthread_mutex_lock(&_mutex);
#endif
    }
    
    void unlock()
    {
   
#ifdef WIN32
        LeaveCriticalSection(&_mutex);
#else
        pthread_mutex_unlock(&_mutex);
#endif
    }
    
	
private:
    DISABLE_EVIL_CONSTRUCTORS(ZwMutex);
#ifdef WIN32
    CRITICAL_SECTION _mutex;
#else
    pthread_mutex_t _mutex;
#endif

};


#endif // _THEFOX_BASE_MUTEXLOCK_H_
