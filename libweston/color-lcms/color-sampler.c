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

#include <libweston/libweston.h>
#include <libweston/linalg-3.h>
#include <lcms2.h>

#include "color.h"
#include "color-properties.h"
#include "shared/weston-assert.h"
#include "color-lcms.h"

/** Release all sampler members. */
void
cmlcms_color_transform_sampler_fini(struct cmlcms_color_transform_sampler *s)
{
	if (s->icc_chain) {
		cmsDeleteTransform(s->icc_chain);
		s->icc_chain = NULL;
	}
}

static void
eval_power(struct weston_vec3f *dst,
	   const struct weston_vec3f *src,
	   size_t len,
	   enum weston_tf_direction dir,
	   float g)
{
	struct weston_vec3f *end = dst + len;

	if (dir == WESTON_INVERSE_TF)
		g = 1.0f / g;

	for (; dst < end; dst++, src++) {
		*dst = WESTON_VEC3F(
			powf(src->r, g),
			powf(src->g, g),
			powf(src->b, g)
		);
	}
}

static void
weston_color_curve_enum_eval(const struct weston_color_curve_enum *curve,
			     struct weston_vec3f *dst,
			     const struct weston_vec3f *src,
			     size_t len)
{
	switch (curve->tf.info->tf) {
	case WESTON_TF_POWER:
		eval_power(dst, src, len, curve->tf_direction, curve->tf.params[0]);
		return;
	case WESTON_TF_GAMMA22:
		eval_power(dst, src, len, curve->tf_direction, 2.2f);
		return;
	default:
		weston_log("Unimplemented transfer function: %s\n", curve->tf.info->desc);
		weston_assert_not_reached(NULL, "unimplemented curve_enum_eval");
		break;
	}
}

/** Evalute the sampler at the given points
 *
 * \param s The sampler.
 * \param[out] dst The destination array.
 * \param[in] src The source array.
 * \param len The length of both arrays.
 */
void
cmlcms_color_transform_sampler_eval(const struct cmlcms_color_transform_sampler *s,
				    struct weston_vec3f *dst,
				    const struct weston_vec3f *src,
				    size_t len)
{
	const struct weston_vec3f *in = src;
	struct weston_vec3f *end = dst + len;
	struct weston_vec3f *out;

	weston_assert_uint32_neq(NULL, s->element_mask, 0);

	if (s->element_mask & CMLCMS_SAMPLER_CURVE1) {
		weston_color_curve_enum_eval(&s->curve1, dst, in, len);
		in = dst;
	}

	if (s->element_mask & CMLCMS_SAMPLER_LIN1) {
		for (out = dst; out < end; out++, in++) {
			*out = weston_v3f_add_v3f(weston_m3f_mul_v3f(s->lin1_matrix, *in),
						  s->lin1_offset);
		}
		in = dst;
	}

	if (s->element_mask & CMLCMS_SAMPLER_ICC_CHAIN) {
		cmsDoTransform(s->icc_chain, in, dst, len);
		in = dst;
	}

	if (s->element_mask & CMLCMS_SAMPLER_LIN2) {
		for (out = dst; out < end; out++, in++) {
			*out = weston_v3f_add_v3f(weston_m3f_mul_v3f(s->lin2_matrix, *in),
						  s->lin2_offset);
		}
		in = dst;
	}

	if (s->element_mask & CMLCMS_SAMPLER_CURVE2) {
		weston_color_curve_enum_eval(&s->curve2, dst, in, len);
		in = dst;
	}
}

static void
sampler_curve_fprint(FILE *fp,
		     int indent,
		     const char *step,
		     const struct weston_color_curve_enum *en)
{
	unsigned i;

	fprintf(fp, "%*s%s, %s", indent, "", step, en->tf.info->desc);
	if (en->tf.info->count_parameters > 0) {
		fprintf(fp, ": R,G,B");
		for (i = 0; i < en->tf.info->count_parameters; i++)
			fprintf(fp, " % .4f", en->tf.params[i]);
	}
	fprintf(fp, "\n");
}

static void
sampler_linear_fprint(FILE *fp,
		      int indent,
		      const char *step,
		      struct weston_mat3f matrix,
		      struct weston_vec3f offset)
{
	unsigned r, c;

	fprintf(fp, "%*s%s\n", indent, "", step);
	for (r = 0; r < 3; r++) {
		fprintf(fp, "%*s", indent + 1, "");
		for (c = 0; c < 3; c++)
			fprintf(fp, " %8.4f", matrix.col[c].el[r]);
		fprintf(fp, " %8.4f\n", offset.el[r]);
	}
}

void
cmlcms_color_transform_sampler_details_fprint(FILE *fp,
					      int indent,
					      const struct cmlcms_color_transform_sampler *s)
{
	if (s->element_mask & CMLCMS_SAMPLER_CURVE1)
		sampler_curve_fprint(fp, indent, "curve1", &s->curve1);

	if (s->element_mask & CMLCMS_SAMPLER_LIN1)
		sampler_linear_fprint(fp, indent, "lin1", s->lin1_matrix, s->lin1_offset);

	if (s->element_mask & CMLCMS_SAMPLER_ICC_CHAIN)
		fprintf(fp, "%*sICC-to-ICC transform pipeline\n", indent, "");

	if (s->element_mask & CMLCMS_SAMPLER_LIN2)
		sampler_linear_fprint(fp, indent, "lin2", s->lin2_matrix, s->lin2_offset);

	if (s->element_mask & CMLCMS_SAMPLER_CURVE2)
		sampler_curve_fprint(fp, indent, "curve2", &s->curve2);
}
