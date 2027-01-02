#ifndef  _ZwTemplate_h_
#define  _ZwTemplate_h_

template <typename T> struct Release_Guard {
  T *data;
  Release_Guard(T *releasable) noexcept : data(releasable) {}
  ~Release_Guard() { data->Release(); }
};
#endif