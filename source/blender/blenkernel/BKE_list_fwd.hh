/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#pragma once

namespace blender::bke {

class GList;
class GListPtr;

template<typename T> class List;
template<typename T> class ListPtr;

template<typename T> constexpr bool is_List_v = false;
template<typename T> constexpr bool is_List_v<List<T>> = true;

template<typename T> constexpr bool is_ListPtr_v = false;
template<typename T> constexpr bool is_ListPtr_v<ListPtr<T>> = true;

}  // namespace blender::bke
