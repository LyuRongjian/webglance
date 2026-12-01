#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincodec.h>

#include <stdlib.h>
#include <string.h>

#include "image_win.h"

// Stage 17, Part 32: stb_image Not recognized WebP. The welcome page avatar is actually WebP bytes (the label says
// Data: image/jpeg). The system WIC is used as a fallback here, and no new third-party libraries are introduced.
// 阶段17 第三十二片：stb_image 不认 WebP，欢迎页头像实际是 WebP 字节（标签写
// data:image/jpeg）。这里用系统 WIC 兜底，不引入新的第三方库。
int mini_ele_wic_decode(const unsigned char *bytes, int len, unsigned char **rgba, int *w, int *h)
{
    if(!bytes || len <= 0 || !rgba || !w || !h) return -1;

    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    int     uninit = SUCCEEDED(hr);

    IWICImagingFactory *factory = NULL;
    IWICStream         *stream  = NULL;
    IWICBitmapDecoder  *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICFormatConverter *conv   = NULL;
    unsigned char      *pixels  = NULL;
    int                 ok      = -1;

    hr = CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                          &IID_IWICImagingFactory, (void **) &factory);
    if(FAILED(hr) || !factory) goto done;

    hr = factory->lpVtbl->CreateStream(factory, &stream);
    if(FAILED(hr) || !stream) goto done;

    hr = stream->lpVtbl->InitializeFromMemory(stream, (BYTE *) bytes, (DWORD) len);
    if(FAILED(hr)) goto done;

    hr = factory->lpVtbl->CreateDecoderFromStream(factory, (IStream *) stream, NULL,
                                                  WICDecodeMetadataCacheOnLoad, &decoder);
    if(FAILED(hr) || !decoder) goto done;

    hr = decoder->lpVtbl->GetFrame(decoder, 0, &frame);
    if(FAILED(hr) || !frame) goto done;

    hr = factory->lpVtbl->CreateFormatConverter(factory, &conv);
    if(FAILED(hr) || !conv) goto done;

    hr = conv->lpVtbl->Initialize(conv, (IWICBitmapSource *) frame, &GUID_WICPixelFormat32bppRGBA,
                                  WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom);
    if(FAILED(hr)) goto done;

    UINT width = 0, height = 0;
    hr = conv->lpVtbl->GetSize(conv, &width, &height);
    if(FAILED(hr) || width == 0 || height == 0 || width > 8192 || height > 8192) goto done;

    UINT stride = width * 4;
    UINT size   = stride * height;
    pixels = (unsigned char *) malloc(size);
    if(!pixels) goto done;

    hr = conv->lpVtbl->CopyPixels(conv, NULL, stride, size, pixels);
    if(FAILED(hr)) goto done;

    *rgba = pixels;
    *w    = (int) width;
    *h    = (int) height;
    pixels = NULL;
    ok = 0;

done:
    free(pixels);
    if(conv) conv->lpVtbl->Release(conv);
    if(frame) frame->lpVtbl->Release(frame);
    if(decoder) decoder->lpVtbl->Release(decoder);
    if(stream) stream->lpVtbl->Release(stream);
    if(factory) factory->lpVtbl->Release(factory);
    if(uninit) CoUninitialize();
    return ok;
}
