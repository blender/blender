/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "COM_meta_data.hh"

namespace blender::compositor {

MetaDataPtr MetaData::create()
{
  return MetaDataPtr(MEM_new<MetaData>(__func__));
}

MetaDataPtr MetaData::copy() const
{
  MetaDataPtr new_data = MetaData::create();
  MetaData &new_meta_data = const_cast<MetaData &>(*new_data);

  new_meta_data.is_non_color_data = this->is_non_color_data;
  new_meta_data.cryptomatte = this->cryptomatte;
  new_meta_data.fields = this->fields;

  return new_data;
}

bool MetaData::is_cryptomatte_layer() const
{
  return !this->cryptomatte.manifest.empty() || !this->cryptomatte.hash.empty() ||
         !this->cryptomatte.conversion.empty();
}

void MetaData::delete_self()
{
  MEM_delete(this);
}

}  // namespace blender::compositor
