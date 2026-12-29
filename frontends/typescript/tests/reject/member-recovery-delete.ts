function clearValues(record: { optional?: number; required: number }) {
  record.optional = 1;
  delete record.optional;
  delete record.required;
}
