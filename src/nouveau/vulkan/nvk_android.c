/*
 * Mesa 3-D graphics library
 *
 * Copyright © 2017, Google Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "nvk_private.h"

#include "nvk_android.h"
#include "nvk_device.h"
#include "nvk_entrypoints.h"
#include "nvk_image.h"
#include "vk_android.h"

#include "vk_device.h"
#include "vk_queue.h"

VKAPI_ATTR VkResult VKAPI_CALL
nvk_QueueSignalReleaseImageANDROID(VkQueue _queue,
                                   uint32_t waitSemaphoreCount,
                                   const VkSemaphore *pWaitSemaphores,
                                   VkImage image,
                                   int *pNativeFenceFd)
{
   VK_FROM_HANDLE(vk_queue, queue, _queue);
   struct vk_device *device = queue->base.device;

   /* This is to workaround nouveau not supporting native_fence_fd cap. On
    * Android, the platform SurfaceFlinger RenderEngine has required
    * EGL_ANDROID_native_fence_sync to import the sync file presented along
    * with the wsi image when the sync fd is not -1.
    *
    * Can drop this if EGL is provided by layering (ANGLE or Zink) on top of
    * Vulkan SYNC_FD and AHB support, or SurfaceFlinger RenderEngine backend
    * is configured to use skiavk so that NVK is used for client composition.
    */
   device->dispatch_table.QueueWaitIdle(_queue);

   *pNativeFenceFd = -1;

   return VK_SUCCESS;
}

#if DETECT_OS_ANDROID && ANDROID_API_LEVEL >= 26
VkResult
nvk_android_ahb_image_init(struct nvk_device *dev,
                           struct nvk_image *img,
                           struct AHardwareBuffer *ahb)
{
   VkResult result;
   assert(img->vk.android_deferred_create_info);

   VkImageDrmFormatModifierExplicitCreateInfoEXT eci;
   VkSubresourceLayout layouts[NVK_MAX_IMAGE_PLANES];

   /* Extract physical bounds and modifier from the Android OS */
   result = vk_android_get_ahb_layout(ahb, &eci, layouts, NVK_MAX_IMAGE_PLANES);
   if (result != VK_SUCCESS)
      return result;

   /* The buffer's modifier and layout, imported as a dma-buf, chained on a
    * local copy: the deferred info outlives this function.
    */
   VkImageCreateInfo create_info = *img->vk.android_deferred_create_info;
   VkExternalMemoryImageCreateInfo external_info = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
      .pNext = create_info.pNext,
      .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
   };
   eci.pNext = &external_info;
   create_info.pNext = &eci;

   /* Save the received tiling (OPTIMAL/LINEAR) and spoof the state
    * to force nvk_image_init to step inside the DRM_FORMAT_MODIFIER block.
    */
   VkImageTiling original_tiling = img->vk.tiling;
   img->vk.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;

   img->vk.drm_format_mod = eci.drmFormatModifier;

   /* nvk_image_init() runs vk_image_init() a second time.  Keep what was
    * set up at vkCreateImage or by the application since: the object base
    * (debug name, private data, client_visible), the AHB handle type (the
    * deferred chain has none, the local one says DMA_BUF) and the
    * compression flags (their struct is not in the deferred chain).
    */
   const struct vk_object_base base = img->vk.base;
   const VkExternalMemoryHandleTypeFlags handle_types =
      img->vk.external_handle_types;
   const VkImageCompressionFlagsEXT compr_flags = img->vk.compr_flags;

   result = nvk_image_init(dev, img, &create_info);

   /* The re-init gave the base a new, empty private data array */
   util_sparse_array_finish(&img->vk.base.private_data);
   img->vk.base = base;
   img->vk.external_handle_types = handle_types;
   img->vk.compr_flags = compr_flags;

   /* Restore the original tiling to preserve Vulkan API correctness */
   img->vk.tiling = original_tiling;

   return result;
}
#endif
