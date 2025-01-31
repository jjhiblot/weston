/*
 * Copyright 2025 Collabora, Ltd.
 *
 * Permission is hereby granted, free of charge, to any person obtaining
 * a copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial
 * portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 * NONINFRINGEMENT.  IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS
 * BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
 * ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "config.h"

#include "color-representation.h"

#include "libweston-internal.h"
#include "pixel-formats.h"
#include "shared/string-helpers.h"
#include "shared/weston-assert.h"
#include "shared/xalloc.h"

#include "color-representation-v1-server-protocol.h"


WL_EXPORT enum weston_color_coefficients
weston_get_default_color_coefficients_for_format(uint32_t drm_format)
{
	const struct pixel_format_info *info;

	info = pixel_format_get_info(drm_format);
	assert(info);

	if (info->color_model == COLOR_MODEL_YUV)
		return WESTON_COLOR_COEFFICIENTS_BT709;
	else
		return WESTON_COLOR_COEFFICIENTS_IDENTITY;
}

WL_EXPORT enum weston_color_range
weston_get_default_color_range_for_format(uint32_t drm_format)
{
	const struct pixel_format_info *info;

	info = pixel_format_get_info(drm_format);
	assert(info);

	if (info->color_model == COLOR_MODEL_YUV)
		return WESTON_COLOR_RANGE_LIMITED;
	else
		return WESTON_COLOR_RANGE_FULL;
}

bool
weston_surface_check_pending_color_representation_valid(
	const struct weston_surface *surface)
{
	const struct weston_surface_state *pend = &surface->pending;
	const struct weston_color_representation *cr =
		&pend->color_representation;
	struct weston_buffer *buffer = NULL;
	bool format_is_yuv;

	if (!surface->color_representation_resource)
		return true;

	if (cr->coefficients == WESTON_COLOR_COEFFICIENTS_INVALID &&
	    cr->range == WESTON_COLOR_RANGE_INVALID)
		return true;

	if (pend->status & WESTON_SURFACE_DIRTY_BUFFER) {
		buffer = pend->buffer;
	} else if (surface->buffer_ref.buffer) {
		buffer = surface->buffer_ref.buffer;
	}

	if (!buffer)
		return true;

	format_is_yuv = buffer->pixel_format->color_model == COLOR_MODEL_YUV;
	if ((format_is_yuv &&
	     cr->coefficients == WESTON_COLOR_COEFFICIENTS_IDENTITY) ||
	    (!format_is_yuv &&
	     cr->coefficients != WESTON_COLOR_COEFFICIENTS_IDENTITY)) {
		wl_resource_post_error(surface->color_representation_resource,
			WP_COLOR_REPRESENTATION_SURFACE_V1_ERROR_PIXEL_FORMAT,
			"wl_surface@%"PRIu32" buffer format not compatible with"
			" color representation",
			wl_resource_get_id(surface->resource));
		return false;
	}

	return true;
}

static void
destroy_color_representation(struct wl_resource *resource)
{
	struct weston_surface *surface =
		wl_resource_get_user_data(resource);

	if (!surface)
		return;

	surface->color_representation_resource = NULL;
	surface->pending.color_representation.alpha_mode = 0;
	surface->pending.color_representation.coefficients =
		WESTON_COLOR_COEFFICIENTS_INVALID;
	surface->pending.color_representation.range =
		WESTON_COLOR_RANGE_INVALID;
	surface->pending.color_representation.chroma_location = 0;

	surface->pending.status |= WESTON_SURFACE_DIRTY_SIZE;
}

static void
cr_destroy(struct wl_client *client,
	   struct wl_resource *resource)
{
	wl_resource_destroy(resource);
}

static void
cr_set_alpha_mode(struct wl_client *client,
		  struct wl_resource *resource,
		  uint32_t alpha_mode)
{
	struct weston_surface *surface =
		wl_resource_get_user_data(resource);

	if (!surface) {
		wl_resource_post_error(resource,
				       WP_COLOR_REPRESENTATION_SURFACE_V1_ERROR_INERT,
				       "The object is inert.");
		return;
	}

	assert(surface->color_representation_resource == resource);

	if (alpha_mode != WP_COLOR_REPRESENTATION_SURFACE_V1_ALPHA_MODE_PREMULTIPLIED_ELECTRICAL) {
		wl_resource_post_error(resource,
				       WP_COLOR_REPRESENTATION_SURFACE_V1_ERROR_ALPHA_MODE,
				       "Invalid alpha mode");
		return;
	}

	/*
	 * We don't currently implement the alpha mode as we only support YCbCr
	 * coefficients and thus formats - and we only support alpha-less YCbCr
	 * formats so far.
	 */
	surface->pending.color_representation.alpha_mode = alpha_mode;
}

static void
cr_set_coefficients_and_range(struct wl_client *client,
			      struct wl_resource *resource,
			      uint32_t coefficients,
			      uint32_t range)
{
	struct weston_surface *surface =
		wl_resource_get_user_data(resource);
	struct weston_color_representation *color_representation =
		&surface->pending.color_representation;

	if (!surface) {
		wl_resource_post_error(resource,
				       WP_COLOR_REPRESENTATION_SURFACE_V1_ERROR_INERT,
				       "The object is inert.");
		return;
	}

	assert(surface->color_representation_resource == resource);

	switch (coefficients) {
	case WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_IDENTITY:
		color_representation->coefficients = WESTON_COLOR_COEFFICIENTS_IDENTITY;
		break;
	case WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT709:
		color_representation->coefficients = WESTON_COLOR_COEFFICIENTS_BT709;
		break;
	case WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT601:
		color_representation->coefficients = WESTON_COLOR_COEFFICIENTS_BT601;
		break;
	case WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT2020:
		color_representation->coefficients = WESTON_COLOR_COEFFICIENTS_BT2020;
		break;
	default:
		goto error;
	}

	switch (range) {
	case WP_COLOR_REPRESENTATION_SURFACE_V1_RANGE_FULL:
		color_representation->range = WESTON_COLOR_RANGE_FULL;
		break;
	case WP_COLOR_REPRESENTATION_SURFACE_V1_RANGE_LIMITED:
		if (coefficients == WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_IDENTITY)
			goto error;
		color_representation->range = WESTON_COLOR_RANGE_LIMITED;
		break;
	default:
		goto error;
	}

	return;

error:
	wl_resource_post_error(resource,
			       WP_COLOR_REPRESENTATION_SURFACE_V1_ERROR_COEFFICIENTS,
			       "Invalid coefficients or range");
}

static void
cr_set_chroma_location(struct wl_client *client,
		       struct wl_resource *resource,
		       uint32_t chroma_location)
{
	struct weston_surface *surface =
		wl_resource_get_user_data(resource);

	if (!surface) {
		wl_resource_post_error(resource,
				       WP_COLOR_REPRESENTATION_SURFACE_V1_ERROR_INERT,
				       "The object is inert.");
		return;
	}

	assert(surface->color_representation_resource == resource);

	surface->pending.color_representation.chroma_location = chroma_location;
}

static const struct wp_color_representation_surface_v1_interface cr_implementation = {
	.destroy = cr_destroy,
	.set_alpha_mode = cr_set_alpha_mode,
	.set_coefficients_and_range = cr_set_coefficients_and_range,
	.set_chroma_location = cr_set_chroma_location,
};

static void
cr_manager_destroy(struct wl_client *client,
                   struct wl_resource *resource)
{
	wl_resource_destroy(resource);
}

static void
cr_manager_create(struct wl_client *client,
                  struct wl_resource *resource,
                  uint32_t id,
                  struct wl_resource *surface_resource)
{
	struct weston_surface *surface =
		wl_resource_get_user_data(surface_resource);

	resource = wl_resource_create(client,
				      &wp_color_representation_surface_v1_interface,
				      1, id);
	if (resource == NULL) {
		wl_client_post_no_memory(client);
		return;
	}

	wl_resource_set_implementation(resource, &cr_implementation, surface,
				       destroy_color_representation);

	surface->color_representation_resource = resource;
}

static const struct wp_color_representation_manager_v1_interface
cr_manager_implementation = {
        .destroy = cr_manager_destroy,
	.get_surface = cr_manager_create,
};

static void
bind_color_representation(struct wl_client *client, void *data, uint32_t version,
                          uint32_t id)
{
        struct wl_resource *resource;
        struct weston_compositor *compositor = data;

	resource = wl_resource_create(client,
				      &wp_color_representation_manager_v1_interface,
				      version, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}

	wl_resource_set_implementation(resource, &cr_manager_implementation,
				       compositor, NULL);

	wp_color_representation_manager_v1_send_supported_alpha_mode(resource,
								     WP_COLOR_REPRESENTATION_SURFACE_V1_ALPHA_MODE_PREMULTIPLIED_ELECTRICAL);

	wp_color_representation_manager_v1_send_supported_coefficients_and_ranges(resource,
										  WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_IDENTITY,
										  WP_COLOR_REPRESENTATION_SURFACE_V1_RANGE_FULL);
	wp_color_representation_manager_v1_send_supported_coefficients_and_ranges(resource,
										  WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT709,
										  WP_COLOR_REPRESENTATION_SURFACE_V1_RANGE_FULL);
	wp_color_representation_manager_v1_send_supported_coefficients_and_ranges(resource,
										  WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT709,
										  WP_COLOR_REPRESENTATION_SURFACE_V1_RANGE_LIMITED);
	wp_color_representation_manager_v1_send_supported_coefficients_and_ranges(resource,
										  WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT601,
										  WP_COLOR_REPRESENTATION_SURFACE_V1_RANGE_FULL);
	wp_color_representation_manager_v1_send_supported_coefficients_and_ranges(resource,
										  WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT601,
										  WP_COLOR_REPRESENTATION_SURFACE_V1_RANGE_LIMITED);
	wp_color_representation_manager_v1_send_supported_coefficients_and_ranges(resource,
										  WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT2020,
										  WP_COLOR_REPRESENTATION_SURFACE_V1_RANGE_FULL);
	wp_color_representation_manager_v1_send_supported_coefficients_and_ranges(resource,
										  WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT2020,
										  WP_COLOR_REPRESENTATION_SURFACE_V1_RANGE_LIMITED);
}

/** Advertise color-representation support
 *
 * Calling this initializes the color-representation protocol support, so that
 * wp_color_representation_manager_v1_interface will be advertised to clients.
 * Essentially it creates a global. Do not call this function multiple times in
 * the compositor's lifetime. There is no way to deinit explicitly, globals will
 * be reaped when the wl_display gets destroyed.
 *
 * \param compositor The compositor to init for.
 * \return Zero on success, -1 on failure.
 */
int
weston_compositor_enable_color_representation_protocol(struct weston_compositor *compositor)
{
        uint32_t version = 1;

	if (!(compositor->renderer->feature_mask & WESTON_RENDERER_FEATURE_COLOR_REP)) {
		weston_log("Color representation not supported by renderer\n");
		return 0;
	}

        if (!wl_global_create(compositor->wl_display,
                              &wp_color_representation_manager_v1_interface,
                              version, compositor, bind_color_representation))
                return -1;

        return 0;
}
